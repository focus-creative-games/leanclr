"""Build the real LeanAOT off/on matrix and stress the optimized paths on Win64."""
import argparse
import csv
import ctypes
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

os.environ['P0_OUT'] = os.environ.get('P5_OUT', 'out/inline-p5')
import inline_p0 as bench
from inline_p0 import ROOT, BCL, OUT, SOURCE, STAGE, TOOL, run

MODES = 'ABXY'  # A/B: switches off, X/Y: on. B and Y select the six CoreLib bodies.
COMPILERS = ('cl', 'clang-cl')


def stats(mode):
    report = json.loads((OUT / mode / 'generic-aot-report.json').read_text())
    return report['instruction_optimizations']


def generate():
    bench.generate()
    for mode in 'XY':
        selected = mode == 'Y'
        run('dotnet', TOOL / 'LeanAOT.dll', '-d', STAGE, '-d', BCL, '-a', 'AotBaseline',
            *(['-a', 'mscorlib'] if selected else []), '-o', OUT / mode,
            '--leanaot-aot-rule-file', OUT / 'rules.xml' if selected else SOURCE / 'aot.xml', log='gen-' + mode)
        s = stats(mode)
        assert s['InlineDefinitions'] == 6 and s['InlineColdPaths'] == 1, s
        assert s['InlineAotCalls' if selected else 'InlineOnlyCalls'] == 6, s
    for mode in 'AB':
        assert not stats(mode)['InlineDefinitions']
    exclude = OUT / 'exclude.xml'
    exclude.write_text('<aot><assembly fullname="AotBaseline" aot="1"/><assembly fullname="mscorlib" aot="0"/></aot>')
    run('dotnet', TOOL / 'LeanAOT.dll', '-d', STAGE, '-d', BCL, '-a', 'AotBaseline', '-o', OUT / 'excluded',
        '--leanaot-aot-rule-file', exclude, log='gen-excluded')
    assert not stats('excluded')['InlineDefinitions']


def generate_tests():
    edges = OUT / 'edges'
    ref = OUT / 'ref/mscorlib.dll'
    edges.mkdir(exist_ok=True)
    ref.parent.mkdir(exist_ok=True)
    for dll in STAGE.glob('*.dll'):
        if dll.name != 'AotBaseline.dll':
            shutil.copy2(dll, edges)
    run('pwsh', '-NoProfile', '-File', SOURCE / 'InlineReference.ps1', TOOL / 'dnlib.dll',
        BCL / 'mscorlib.dll', ref, log='ref')
    sdk = next(s for s in reversed(subprocess.check_output(['dotnet', '--list-sdks'], text=True).splitlines())
               if s.startswith('10.'))
    version, path = sdk.split(' [')
    run('dotnet', Path(path.rstrip(']')) / version / 'Roslyn/bincore/csc.dll', '/nologo', '/noconfig',
        '/optimize+', '/nostdlib+', '/r:' + str(ref), '/target:library', '/out:' + str(edges / 'AotBaseline.dll'),
        SOURCE / 'InlineEdges.cs', log='edges')
    for mode, flags in [('T', []), ('diag', ['--leanaot-diagnostics', 'full']),
                        ('U', ['-a', 'mscorlib', '--leanaot-packed-int32-returns', '--leanaot-lightweight-returns',
                               '--leanaot-status-out-returns', '--leanaot-share-reference-generics'])]:
        run('dotnet', TOOL / 'LeanAOT.dll', '-d', edges, '-d', BCL, '-a', 'AotBaseline', '-o', OUT / mode,
            '--leanaot-aot-rule-file', OUT / 'rules.xml' if mode == 'U' else SOURCE / 'aot.xml', *flags, log='gen-' + mode)
    s = stats('T')
    assert s['InlineIntrinsics'] >= 21 and s['InlineConstrained'] == 1 and s['InlineColdPaths'] >= 4, s
    assert not stats('diag')['InlineDefinitions'] and not stats('diag')['InlineIntrinsics']
    assert stats('U')['InlineColdPaths'] >= 4
    code = (OUT / 'T' / bench.CALLER).read_text()
    assert 'leanclr_inline_' in code
    for line in code.splitlines():
        if 'leanclr_inline_' in line:
            assert '_Opaque_' not in line and '_Initialized_Sum_' not in line and '_Virtual_' not in line


def check(cc, mode):
    edges = OUT / 'edges'
    exe = OUT / cc / mode / 'bench.exe'
    for case in ['Dispatch', 'Exceptions', 'Intrinsics', 'Roots']:
        result = json.loads(subprocess.check_output([exe, edges, case, '4096', '7']))
        assert result['entry'] == 'aot' and int(result['checksum']) == 1, result
        if case == 'Roots':
            assert result['gc_count_delta'] >= 4 * 4096, result
        print(cc, mode, case, 'passed, collections', result['gc_count_delta'], flush=True)
    # Alter the GUID in a private copy only. The original managed setup is the positive control.
    bad = OUT / 'mismatch'
    bad.mkdir(exist_ok=True)
    for dll in edges.glob('*.dll'):
        shutil.copy2(dll, bad)
    raw = (edges / 'mscorlib.dll').read_bytes()
    marker = (OUT / mode / 'modules_registration.cpp').read_text().split('s_inline_corelib_mvid[] = {')[1].split('}')[0]
    guid = bytes(map(int, marker.split(',')))
    assert guid in raw
    (bad / 'mscorlib.dll').write_bytes(raw.replace(guid, bytes([guid[0] ^ 1]) + guid[1:]))
    failed = subprocess.run([exe, bad, 'Dispatch', '1', '7'], capture_output=True)
    assert failed.returncode == 1 and b'Initialize runtime' in failed.stderr, failed


def corelib_cost():
    """Run after timing so that compilation and large allocations cannot perturb the microbenchmarks."""
    query = ctypes.WinDLL('kernel32').K32GetProcessMemoryInfo
    counters = (ctypes.c_size_t * 11)()
    with (OUT / 'corelib-cost.csv').open('w', newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['trial', 'inline', 'seconds', 'peak_working_set_bytes', 'cpp_bytes', 'cpp_units'])
        for trial in range(4):
            for enabled in ((0, 1) if trial % 2 == 0 else (1, 0)):
                dest = OUT / ('library-on' if enabled else 'library-off')
                cmd = ['dotnet', TOOL / 'LeanAOT.dll', '-d', BCL, '-a', 'mscorlib', '-o', dest]
                if not enabled:
                    cmd.append('--leanaot-disable-inline-calls')
                peak = 0
                start = time.perf_counter()
                with dest.with_suffix('.log').open('wb') as log, subprocess.Popen(
                        cmd, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT) as process:
                    while process.poll() is None:
                        if query(ctypes.c_void_p(int(process._handle)), ctypes.byref(counters), ctypes.sizeof(counters)):
                            peak = max(peak, counters[1])
                        time.sleep(.02)
                    assert process.returncode == 0 and peak, dest
                duration = time.perf_counter() - start
                units = list(dest.glob('*.cpp'))
                writer.writerow([trial, enabled, round(duration, 3), peak, sum(p.stat().st_size for p in units), len(units)])
                f.flush()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reuse', action='store_true', help='Run existing binaries')
    parser.add_argument('--summary', action='store_true')
    parser.add_argument('--corelib-cost', action='store_true', help='Also measure full mscorlib generation with and without inlining')
    args = parser.parse_args()
    if not args.summary:
        if not args.reuse:
            if OUT.exists() and any(OUT.iterdir()):
                parser.error('Choose a new P5_OUT or use --reuse')
            OUT.mkdir(exist_ok=True, parents=True)
            os.environ['MSBuildEnableWorkloadResolver'] = 'false'
            os.environ['DOTNET_CLI_TELEMETRY_OPTOUT'] = '1'
            run('dotnet', 'build', ROOT / 'src/leanaot/LeanAOT/LeanAOT.csproj', '-c', 'Release', '-p:Platform=AnyCPU', log='tool')
            generate()
            generate_tests()
            for cc in COMPILERS:
                run('cmake', '-S', SOURCE, '-B', OUT / cc, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                    '-DCMAKE_C_COMPILER=' + cc, '-DCMAKE_CXX_COMPILER=' + cc,
                    '-DLEANCLR_BENCH_GENERATED_DIR=' + str(OUT / 'A'), log=cc + '-configure')
                run('cmake', '--build', OUT / cc, '--target', 'leanclr', '-j', '12', log=cc + '-runtime')
                bench.build(cc, MODES + 'TU')
        for cc in COMPILERS:
            for mode in 'TU':
                check(cc, mode)
        bench.disassemble(MODES)
        bench.measure(MODES)
    bench.summary(MODES)
    if args.corelib_cost:
        corelib_cost()


if __name__ == '__main__':
    main()
