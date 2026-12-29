"""Check Span lowering and time the 4 KiB SumPairs case from #18 on Win64."""
import json
import os
import re
import shutil
import statistics
import subprocess
from pathlib import Path

import instruction_passes as passes
from run_il_families import ROOT, SOURCE

OUT = ROOT / 'out/span'
STAGE = OUT / 'managed'
GEN = OUT / 'generated'
NATIVE = OUT / 'native'


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def generate():
    STAGE.mkdir(parents=True, exist_ok=True)
    os.environ['MSBuildEnableWorkloadResolver'] = 'false'
    run('dotnet', 'build', ROOT / 'src/leanaot/LeanAOT/LeanAOT.csproj', '-c', 'Release')
    if hasattr(passes, 'compiler'):
        cc = passes.compiler(STAGE)
    else:
        sdks = subprocess.check_output(['dotnet', '--list-sdks'], text=True).splitlines()
        sdk = next(s for s in reversed(sdks) if s.startswith('10.'))
        version, path = sdk.split(' [')
        cc = ['dotnet', Path(path.rstrip(']')) / version / 'Roslyn/bincore/csc.dll',
              '/nologo', '/noconfig', '/optimize+', '/nostdlib+', '/r:' + str(passes.BCL / 'mscorlib.dll')]
        for lib in passes.DEPS:
            shutil.copy2(passes.BCL / (lib + '.dll'), STAGE)
    run(*cc, '/target:library', '/out:' + str(STAGE / 'AotBaseline.dll'), SOURCE / 'SpanCases.cs')
    run('dotnet', passes.TOOL / 'LeanAOT.dll', *getattr(passes, 'PROFILE', []),
        '-d', STAGE, '-d', passes.BCL, '-a', 'AotBaseline', '-o', GEN,
        '--leanaot-aot-rule-file', SOURCE / 'aot.xml')
    report = json.loads((GEN / 'generic-aot-report.json').read_text())
    assert not report['method_fallbacks'], report['method_fallbacks']
    code = '\n'.join(f.read_text() for f in GEN.glob('AotBaseline.method_body*.cpp'))
    seen = set()
    for block in code.split('// IL_')[1:]:
        line = block.splitlines()[0]
        match = re.search(r'System\.(ReadOnlySpan|Span)`1<([^>]+)>::(get_Length|get_IsEmpty|get_Item|Slice)\(([^)]*)\)', line)
        if not match:
            continue
        kind, element, method, params = match.groups()
        if element.endswith(('/Packed', '/Explicit')):
            assert '___span' not in block, line
            seen.add(element.split('/')[-1])
        else:
            assert '___span' in block and 'leanclr_generated_direct_call_bridge_' not in block, line
            seen.add((kind, method, params))
    assert {'Packed', 'Explicit'} <= seen
    for kind in ('Span', 'ReadOnlySpan'):
        for name, args in [('get_Length', ''), ('get_IsEmpty', ''), ('get_Item', 'System.Int32'),
                           ('Slice', 'System.Int32'), ('Slice', 'System.Int32,System.Int32')]:
            assert (kind, name, args) in seen, (kind, name, args)


def main():
    generate()
    run('cmake', '-S', SOURCE, '-B', NATIVE, '-A', 'x64', *getattr(passes, 'CMAKE_PROFILE', []),
        '-DLEANCLR_BENCH_GENERATED_DIR=' + str(GEN))
    run('cmake', '--build', NATIVE, '--config', 'Release', '--target', 'il-interp', 'il-aot', '--parallel', '4')
    buf = bytes((i * 31 + 7) & 255 for i in range(4096))
    expected = sum(int.from_bytes(buf[i:i+2], 'little') for i in range(0, len(buf), 2)) * 500 & 0xffffffff
    for exe, entry in [('il-interp', 'interpreter'), ('il-aot', 'aot')]:
        for method, value in [('SpanEdges', 7), ('SpanBounds', 255), ('SpanLayouts', 31), ('SpanPairs', expected)]:
            samples = []
            for _ in range(3 if method == 'SpanPairs' else 1):
                row = json.loads(subprocess.check_output([NATIVE / 'Release' / (exe + '.exe'), STAGE, method, '500', '7']))
                assert row['entry'] == entry and int(row['checksum']) == value, row
                samples.append(row['ns_per_op'])
            print(entry, method, 'passed', f'{statistics.median(samples):.1f} ns/round' if len(samples) > 1 else '')


if __name__ == '__main__':
    main()
