"""Win64 A/B tests for the interpreter copy pass and LeanAOT IL patterns."""
import ctypes
import json
import os
from pathlib import Path
import random
import shutil
import statistics
import struct
import subprocess
import sys
import time

from run_il_families import NAMES, SOURCE, ROOT

OUT = ROOT / 'out/instruction-passes'
STAGE = OUT / 'managed'
BCL = Path(os.environ.get('LEANCLR_NET10_RUNTIME_DIR',
                          ROOT / 'out/net10-runtime-win-x64/runtimes/win-x64/lib/net10.0')).resolve()
PROFILE = ['--leanaot-runtime-api-profile', 'coreclr-net10']
CMAKE_PROFILE = ['-DLEANCLR_BCL_ADAPTER=CORECLR_NET10', '-DLEANCLR_EXECUTION_PROFILE=FULL']
TOOL = ROOT / 'out/dotnet/LeanAOT/Release/net8.0'
CASES = NAMES + 'Copy32 Copy64 BoxBranch BoxCompare TypeExact TypeGeneric PassEdges PassIL'.split()
FLAGS = ['--leanaot-disable-box-null-folding', '--leanaot-disable-typeof-fusion']


def run(cmd, log):
    with (OUT / (log + '.log')).open('w') as f:
        subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, check=True, cwd=ROOT)


def compiler(stage):
    if not (BCL / 'System.Private.CoreLib.dll').exists():
        raise FileNotFoundError('Set LEANCLR_NET10_RUNTIME_DIR to the .NET 10 win-x64 runtime')
    sdk = next(s for s in reversed(subprocess.check_output(['dotnet', '--list-sdks'], text=True).splitlines())
               if s.startswith('10.'))
    version, home = sdk.split(' [')
    csc = Path(home.rstrip(']')) / version / 'Roslyn/bincore/csc.dll'
    for dll in BCL.glob('*.dll'):
        shutil.copy2(dll, stage)
    refs = ('System.Private.CoreLib', 'System.Runtime', 'System.Console')
    return ['dotnet', csc, '/nologo', '/noconfig', '/optimize+', '/nostdlib+',
            *['/r:' + str(BCL / (lib + '.dll')) for lib in refs]]


def generate():
    STAGE.mkdir(exist_ok=True, parents=True)
    os.environ['MSBuildEnableWorkloadResolver'] = 'false'
    run(['dotnet', 'build', ROOT / 'src/leanaot/LeanAOT/LeanAOT.csproj', '-c', 'Release'], 'build')
    raw = OUT / 'AotBaseline.dll'
    run([*compiler(STAGE), '/target:exe', '/main:PassOracle', '/out:' + str(raw),
         SOURCE / 'Benchmarks.cs', SOURCE / 'PassCases.cs'], 'csc')
    run(['pwsh', '-NoProfile', '-File', SOURCE / 'PassIL.ps1', TOOL / 'dnlib.dll',
         raw, STAGE / raw.name], 'il')
    (STAGE / 'AotBaseline.runtimeconfig.json').write_text(json.dumps({'runtimeOptions': {
        'tfm': 'net10.0', 'framework': {'name': 'Microsoft.NETCore.App', 'version': '10.0.0'}}}))
    for mode, flags in [('off', FLAGS), ('on', []), ('box', FLAGS[1:]), ('type', FLAGS[:1])]:
        directory = OUT / mode
        run(['dotnet', TOOL / 'LeanAOT.dll', *PROFILE, '-d', STAGE, '-d', BCL, '-a', 'AotBaseline',
             '-o', directory, '--leanaot-aot-rule-file', SOURCE / 'aot.xml', *flags], 'gen-' + mode)
        stats = json.loads((directory / 'generic-aot-report.json').read_text())['instruction_optimizations']
        print(mode, stats, flush=True)


def build():
    generate()
    for mode in ('on', 'off', 'box', 'type'):
        native = OUT / 'native'
        run(['cmake', '-S', SOURCE, *CMAKE_PROFILE, '-B', native, '-A', 'x64', '-DCMAKE_TRY_COMPILE_CONFIGURATION=Release',
             '-DCMAKE_EXE_LINKER_FLAGS_RELEASE=/INCREMENTAL:NO',
             '-DLEANCLR_BENCH_GENERATED_DIR=' + str(OUT / mode)], 'configure-' + mode)
        run(['cmake', '--build', native, '--config', 'Release', '--target', 'il-aot', 'il-interp',
             'opcode-census', '--parallel', '6'], 'build-' + mode)
        shutil.copy2(native / 'Release/il-aot.exe', OUT / (mode + '.exe'))
    # Use a separate Ninja build from the x64 developer shell.
    run(['cmake', '-S', SOURCE, *CMAKE_PROFILE, '-B', OUT / 'clang', '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
         '-DCMAKE_CXX_COMPILER=' + os.getenv('CLANG_CL', 'clang-cl'),
         '-DCMAKE_C_COMPILER=' + os.getenv('CLANG_CL', 'clang-cl'),
         '-DLEANCLR_BENCH_GENERATED_DIR=' + str(OUT / 'on')], 'clang-configure')
    run(['cmake', '--build', OUT / 'clang', '--target', 'il-interp', 'opcode-census', '-j', '6'], 'clang')


def text_size(path):
    data = path.read_bytes()
    pe = struct.unpack_from('<I', data, 60)[0]
    start = pe + 24 + struct.unpack_from('<H', data, pe + 20)[0]
    for i in range(struct.unpack_from('<H', data, pe + 6)[0]):
        pos = start + 40 * i
        if data[pos:pos + 6] == b'.text\0':
            return struct.unpack_from('<I', data, pos + 8)[0]
    raise ValueError(path)


def check_artifacts():
    sizes = {}
    for mode in ('on', 'off', 'box', 'type'):
        folder = OUT / mode
        report = json.loads((folder / 'generic-aot-report.json').read_text())
        stats = report['instruction_optimizations']
        assert not report['method_fallbacks'], report['method_fallbacks']
        assert bool(stats['BoxNullFolded']) == (mode in ('box', 'on'))
        assert bool(stats['TypeOfFused']) == (mode in ('type', 'on'))
        if mode in ('on', 'box'):
            assert stats['BoxNullReference'] and stats['BoxNullUncertainOrNullable']
        if mode in ('on', 'type'):
            assert stats['TypeOfUnsupported'] == 1
        body = (folder / 'generic_methods_part0.cpp').read_text()
        boxes = [s for s in body.splitlines() if 'LEANCLR_CODEGEN_BOX_OBJECT(' in s]
        assert any('EscapeBox<System.UInt32>' in s for s in boxes)
        assert any('Choose<System.Nullable' in s for s in boxes)
        for method in ('Choose', 'Present', 'TestProducer'):
            assert any(method + '<System.UInt32>' in s for s in boxes) == (mode in ('type', 'off'))
        assert ('Reflection::get_klass_reflection_object(' in body) == (mode in ('on', 'type'))
        main = (folder / 'AotBaseline.method_body_part1.cpp').read_text()
        assert (body + main).count('Reflection::get_klass_reflection_object(') == stats['TypeOfFused']
        if mode in ('on', 'off'):
            sizes[mode] = {'stats': stats, 'text_bytes': text_size(OUT / (mode + '.exe')),
                           'cpp_bytes': sum(f.stat().st_size for f in folder.glob('*.cpp'))}
    return sizes


ENGINES = {'msvc': OUT / 'native/Release', 'clang': OUT / 'clang', 'aot': OUT}
MODES = ['off', 'on']


def measure(engine, mode, name, n, expected):
    exe = ENGINES[engine] / (mode + '.exe' if engine == 'aot' else 'il-interp.exe')
    cmd = [exe, STAGE, name, str(n), '19']
    if engine != 'aot' and mode == 'off':
        cmd.append('--no-passes')
    row = json.loads(subprocess.check_output(cmd))
    assert row['checksum'] == expected, (cmd, row, expected)
    assert (row['entry'] == 'aot') == (engine == 'aot'), row
    assert not row['gc_count_delta'], row
    if engine == 'aot' and name in ('BoxBranch', 'BoxCompare'):
        assert row['used_bytes_delta'] == 24 + (24 * n if mode == 'off' else 0), row
    return {k: row[k] for k in ('ns_per_op', 'ir_bytes', 'translate_ns', 'first_ns', 'used_bytes_delta')}


def census(engine, mode):
    cmd = [ENGINES[engine] / 'opcode-census.exe', 'System.Private.CoreLib', BCL]
    if mode == 'off':
        cmd.append('--no-passes')
    result = subprocess.run(cmd, capture_output=True, text=True, check=True)
    size, ns = map(int, result.stderr.split())
    lines = result.stdout.splitlines()
    return dict(methods=sum(s.endswith(' ok') for s in lines),
                ops=sum(int(s.split()[2]) for s in lines if s.startswith('L ')),
                ir_bytes=size, translate_ns=ns)


def oracle(counts):
    cmd = ['dotnet', STAGE / 'AotBaseline.dll', *map(str, counts)]
    return dict(zip(CASES, subprocess.check_output(cmd, text=True).splitlines(), strict=True))


def benchmark():
    if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(-1), 4):
        raise OSError('Cannot pin to CPU 2')
    sizes = check_artifacts()
    print(sizes, flush=True)
    counts = {c: (120000 if c in ('NewArray', 'Allocation', 'Boxing', 'BoxBranch', 'BoxCompare') else
                  150000 if c.startswith('Type') else 500000) for c in CASES}
    counts.update(PassEdges=101, PassIL=101)
    expected = oracle(counts.values())
    assert int(expected['PassEdges']) > 12 and expected['PassIL'] == '26'
    for engine in ENGINES:
        for mode in MODES:
            measure(engine, mode, 'PassIL', 100, '25')
            for c in CASES:
                measure(engine, mode, c, counts[c], expected[c])
    print('Oracle checks passed', flush=True)
    rng = random.Random(1729)
    tasks = [(engine, c) for engine in ENGINES for c in CASES[:-2]]
    tasks += [('msvc', 'System.Private.CoreLib'), ('clang', 'System.Private.CoreLib')]
    samples = []
    for i in range(9):
        rng.shuffle(tasks)
        for engine, c in tasks:
            for mode in rng.sample(MODES, 2):
                r = census(engine, mode) if c == 'System.Private.CoreLib' else measure(engine, mode, c, counts[c], expected[c])
                samples.append(dict(round=i, engine=engine, mode=mode, case=c, **r))
        print('Round', i+1, flush=True)
        (OUT / 'samples.json').write_text(json.dumps(dict(counts=counts, checksums=expected,
                                                       sizes=sizes, samples=samples)))


def repeat():
    if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(-1), 4):
        raise OSError('Cannot pin to CPU 2')
    first = json.loads((OUT / 'samples.json').read_text())['samples']
    rng = random.Random(703)
    counts = {c: 2000000 for c in CASES}
    for c in ('Boxing', 'Allocation', 'NewArray', 'BoxCompare', 'BoxBranch'):
        counts[c] = 400000
    counts.update(PassEdges=101, PassIL=100, TypeExact=400000, TypeGeneric=400000)
    expected = oracle(counts.values())
    pairs = []
    for engine in ENGINES:
        for case in CASES[:-2]:
            base, opt = [statistics.median(r['ns_per_op'] for r in first if
                         r['case'] == case and r['engine'] == engine and r['mode'] == m) for m in MODES]
            if opt > 1.03 * base or (engine != 'aot' and case in ('Copy32', 'Copy64', 'Convert', 'Switch')):
                pairs.append((engine, case))
    samples = []
    for i in range(15):
        rng.shuffle(pairs)
        for engine, c in pairs:
            for mode in rng.sample(MODES, 2):
                r = measure(engine, mode, c, counts[c], expected[c])
                samples.append(dict(round=i, engine=engine, mode=mode, case=c, **r))
        print('Repeat', i+1, flush=True)
    (OUT / 'repeat.json').write_text(json.dumps(dict(counts=counts, samples=samples)))


def original_suite():
    # Hold layout constant by leaving out the extra pattern fixtures.
    stage = OUT / 'original'
    stage.mkdir(exist_ok=True)
    run([*compiler(stage), '/target:exe', '/out:' + str(stage / 'AotBaseline.dll'),
         SOURCE / 'Benchmarks.cs'], 'original-csc')
    generated = []
    for mode, flags in [('off', FLAGS), ('on', [])]:
        folder = OUT / ('original-' + mode)
        run(['dotnet', TOOL / 'LeanAOT.dll', *PROFILE, '-d', stage, '-d', BCL, '-a', 'AotBaseline', '-o', folder,
             '--leanaot-aot-rule-file', SOURCE / 'aot.xml', *flags], 'original-' + mode)
        generated.append({f.name: f.read_bytes() for f in folder.iterdir() if f.suffix in ('.h', '.cpp')})
    assert generated[0] and generated[0] == generated[1]
    print('Original suite: identical generated sources', len(generated[0]))


def retry():
    # Inject only into a dedicated fixture, never into measured or runtime code.
    stage, folder = OUT / 'retry-managed', OUT / 'retry-generated'
    stage.mkdir(exist_ok=True)
    run([*compiler(stage), '/target:library', '/out:' + str(stage / 'AotBaseline.dll'),
         SOURCE / 'TypeRetry.cs'], 'retry-csc')
    run(['dotnet', TOOL / 'LeanAOT.dll', *PROFILE, '-d', stage, '-d', BCL, '-a', 'AotBaseline', '-o', folder,
         '--leanaot-aot-rule-file', SOURCE / 'aot.xml'], 'retry-gen')
    cpp = folder / 'AotBaseline.method_body_part1.cpp'
    code = cpp.read_text()
    lookup = 'leanclr::vm::Reflection::get_klass_reflection_object('
    assert code.count(lookup) == 1
    cpp.write_text('#include "type_retry.h"\n' + code.replace(lookup, 'fail_first_lookup('))
    shutil.copy2(SOURCE / 'type_retry.h', folder)
    native = OUT / 'native'
    run(['cmake', '-S', SOURCE, *CMAKE_PROFILE, '-B', native, '-DCMAKE_EXE_LINKER_FLAGS_RELEASE=/INCREMENTAL:NO',
         '-DLEANCLR_BENCH_GENERATED_DIR=' + str(folder)], 'retry-configure')
    run(['cmake', '--build', native, '--config', 'Release', '--target', 'il-aot', '--parallel', '6'], 'retry-build')
    row = json.loads(subprocess.check_output([native / 'Release/il-aot.exe', stage, 'Retry', '1', '19']))
    assert row['entry'] == 'aot' and row['checksum'] == '19', row
    print('Type lookup failure and retry passed')


def debug_symbols():
    # Roslyn emits portable PDBs. Compare identical DLLs with and without symbols.
    debug = OUT / 'pdb'
    bare = OUT / 'bare'
    for folder in (debug, bare):
        folder.mkdir(exist_ok=True)
    compiler(bare)
    run([*compiler(debug), '/target:library', '/debug:portable', '/out:' + str(debug / 'AotBaseline.dll'),
         SOURCE / 'Benchmarks.cs', SOURCE / 'PassCases.cs'], 'pdb-build')
    shutil.copy2(debug / 'AotBaseline.dll', bare)
    for engine in ('msvc', 'clang'):
        exe = ENGINES[engine] / 'il-interp.exe'
        rows = [json.loads(subprocess.check_output([exe, folder, 'Copy32', '101', '19', *args]))
                for folder in (bare, debug) for args in (['--no-passes'], [])]
        sizes = [row['ir_bytes'] for row in rows]
        assert len({r['checksum'] for r in rows}) == 1
        assert sizes[0] == sizes[2] == sizes[3] and sizes[1] < sizes[0], sizes
        print(engine, 'portable PDB', sizes)


def isolate():
    if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(-1), 4):
        raise OSError('Cannot pin to CPU 2')
    rng = random.Random(982)
    variants = ['off', 'on', 'box', 'type']
    times = {m: [] for m in variants}
    modes = {m: [] for m in variants}
    n = 600000
    expected = oracle([n] * len(CASES))['Boxing']
    for i in range(31):
        for mode in rng.sample(variants, 4):
            row = measure('aot', mode, 'Boxing', n, expected)
            assert row['used_bytes_delta'] == 24 * (1 + n)
            modes[mode].append(row['ns_per_op'])
    for i in range(9):
        for mode in rng.sample(variants, 4):
            flags = {'off': FLAGS, 'on': [], 'box': FLAGS[1:], 'type': FLAGS[:1]}[mode]
            t = time.perf_counter()
            run(['dotnet', TOOL / 'LeanAOT.dll', *PROFILE, '-d', STAGE, '-d', BCL, '-a', 'AotBaseline',
                 '-o', OUT / 'gen-time', '--leanaot-aot-rule-file', SOURCE / 'aot.xml', *flags], 'gen-time')
            times[mode].append((time.perf_counter()-t)*1000)
    (OUT / 'isolate.json').write_text(json.dumps(dict(boxing=modes, generation_ms=times)))
    for key, values in modes.items():
        print(key, statistics.median(values), statistics.median(times[key]))


def export_summary():
    import csv
    with (OUT / 'summary.csv').open('w', newline='') as fp:
        writer = csv.writer(fp)
        writer.writerow(['run', 'engine', 'workload', 'iterations', 'rounds', 'off_ns', 'off_mad',
                         'on_ns', 'on_mad', 'delta_pct', 'off_ir_bytes', 'on_ir_bytes',
                         'off_managed_bytes', 'on_managed_bytes', 'off_first_ns', 'on_first_ns'])
        for run_name in ('samples', 'repeat'):
            data = json.loads((OUT / (run_name + '.json')).read_text())
            for engine, case in sorted({(r['engine'], r['case']) for r in data['samples']}):
                pair = [[r for r in data['samples'] if r['engine'] == engine and r['case'] == case and
                         r['mode'] == mode] for mode in MODES]
                timings = []
                for group in pair:
                    key = 'translate_ns' if case == 'System.Private.CoreLib' else 'ns_per_op'
                    values = [r[key] for r in group]
                    median = statistics.median(values)
                    timings.extend([median, round(statistics.median(abs(x-median) for x in values), 6)])
                extra = [statistics.median(r[k] for r in group) if k in group[0] else ''
                         for k in ('ir_bytes', 'used_bytes_delta', 'first_ns') for group in pair]
                writer.writerow([run_name, engine, case, data['counts'].get(case, 1), len(pair[0]), *timings,
                                 round((timings[2]/timings[0]-1)*100, 2), *extra])


if __name__ == '__main__':
    if '--summary' in sys.argv:
        export_summary()
    elif '--original' in sys.argv:
        original_suite()
    elif '--retry' in sys.argv:
        retry()
    elif '--pdb' in sys.argv:
        debug_symbols()
    elif '--isolate' in sys.argv:
        isolate()
    elif '--repeat' in sys.argv:
        repeat()
    else:
        if '--skip-build' not in sys.argv:
            build()
        benchmark()
