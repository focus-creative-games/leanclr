"""Build and measure diagnostics on the same managed IL, Windows x64."""
import argparse
import ctypes
import csv
import json
import os
from pathlib import Path
import random
import shutil
import statistics
import subprocess

from run_il_families import NAMES, SOURCE, DEPS, ROOT
from instruction_passes import text_size

OUT = ROOT / 'out/diag'
STAGE = OUT / 'managed'
BCL = ROOT / 'src/libraries/mono-4.5'
TOOL = ROOT / 'out/dotnet/LeanAOT/Release/net8.0/LeanAOT.dll'
LEVELS = {'OFF': 'off', 'BASIC': 'stack', 'FULL': 'full'}
CASES = NAMES + ['DiagMixed', 'DiagEdges']


def run(args, name):
    with (OUT / (name + '.log')).open('w') as log:
        subprocess.run(args, cwd=ROOT, check=True, stdout=log, stderr=subprocess.STDOUT)


def generate():
    STAGE.mkdir(exist_ok=True, parents=True)
    os.environ['MSBuildEnableWorkloadResolver'] = 'false'
    run(['dotnet', 'build', ROOT / 'src/leanaot/LeanAOT/LeanAOT.csproj', '-c', 'Release'], 'build')
    csc = Path(os.environ['WINDIR']) / 'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
    run([csc, '/nologo', '/noconfig', '/optimize+', '/nostdlib+', '/target:exe', '/main:DiagOracle',
         '/out:' + str(STAGE / 'AotBaseline.dll'), '/r:' + str(BCL / 'mscorlib.dll'), '/r:' + str(BCL / 'System.dll'),
         SOURCE / 'Benchmarks.cs', SOURCE / 'DiagnosticCases.cs'], 'csc')
    for dep in DEPS:
        shutil.copy2(BCL / (dep + '.dll'), STAGE)
    (STAGE / 'AotBaseline.runtimeconfig.json').write_text(json.dumps({'runtimeOptions': {
        'tfm': 'net10.0', 'framework': {'name': 'Microsoft.NETCore.App', 'version': '10.0.0'}}}))
    for level, flag in LEVELS.items():
        generate_aot(level, flag)
    generate_aot('protocols', 'full', ['--leanaot-share-reference-generics', '--leanaot-lightweight-returns',
                                       '--leanaot-packed-int32-returns', '--leanaot-status-out-returns',
                                       '--leanaot-enable-pgo-profile'])
    generate_aot('filtered', 'full', ['--leanaot-diagnostics-filter', '::DiagLeaf'])
    generate_aot('compact', 'full', ['--leanaot-diagnostics-compact'])
    generate_aot('nullchecks', 'full', ['--emit-null-checks'])


def generate_aot(level, flag, extra=()):
    gen = OUT / ('gen-' + level)
    run(['dotnet', TOOL, '-d', STAGE, '-d', BCL, '-a', 'AotBaseline', '-o', gen,
         '--leanaot-aot-rule-file', SOURCE / 'diagnostics.xml', '--leanaot-diagnostics', flag, *extra], 'gen-' + level)
    report = json.loads((gen / 'generic-aot-report.json').read_text())
    code = ''.join(f.read_text() for f in gen.glob('*.cpp'))
    assert code.count('diagnostics::AotScope') == report['diagnostics']['bodies']
    if level == 'filtered':
        assert report['diagnostics']['bodies'] == 1 and report['diagnostics']['omitted'] == 53
        assert report['diagnostics']['coverage'] == 1/54
    if flag == 'off':
        assert '___diag' not in code and report['diagnostics']['coverage'] == 0
    elif level != 'filtered':
        assert 'resume_profiled' in code and 'DiagCatch' in code and report['diagnostics']['coverage'] == 1
    print(level, report['diagnostics'], report['method_fallbacks'], flush=True)


VARIANTS = ('compact', 'nullchecks', 'filtered')


def exe(engine, level):
    if level.startswith('before-'):
        return OUT / level / 'il-aot.exe'
    if level in VARIANTS:
        return OUT / 'FULL/Release' / f'il-{level}.exe'
    if engine == 'clang':
        return OUT / ('clang-' + level) / 'il-interp.exe'
    return OUT / level / 'Release' / ('il-aot.exe' if engine == 'aot' else 'il-interp.exe')


ENGINES = ['msvc', 'clang', 'aot']
MODES = [('OFF', 'idle'), ('LITE', 'idle'), ('LITE', 'counters'),
         ('BASIC', 'idle'), ('BASIC', 'counters'), ('BASIC', 'stack'),
         ('FULL', 'idle'), ('FULL', 'counters'), ('FULL', 'instrument')]


def invoke(engine, level, mode, case, n, expected, trace=None):
    command = [exe(engine, level), STAGE, case, str(n), '19']
    if mode != 'idle':
        command.append(mode)
    if trace:
        command.append(trace)
    row = json.loads(subprocess.check_output(command))
    assert row['checksum'] == expected and row['entry'] == ('aot' if engine == 'aot' else 'interpreter'), row
    assert row['gc_count_delta'] == 0, row
    if mode != 'idle':
        # GC pressure counts aligned payload, heap usage includes size-class slack.
        assert 0 < row['alloc'] <= row['used_bytes_delta'], row
    if mode in ('instrument', 'stack', 'events'):
        if level == 'filtered':
            assert case == 'DiagMixed' and row['calls'] == n*2, row
        elif case in ('Calls', 'DiagMixed'):
            assert row['calls'] == n * (2 if case == 'DiagMixed' else 1) + 1, row
        if case == 'DiagEdges':
            assert row['handoffs'] == int(engine == 'aot') and row['errors'] >= 1, row
    return row


def oracle(counts):
    output = subprocess.check_output(['dotnet', STAGE / 'AotBaseline.dll', *map(str, counts.values())], text=True)
    return dict(zip(CASES, output.splitlines(), strict=True))


def verify_specializations(expected, decode):
    import re
    for level in [*LEVELS, 'protocols', *VARIANTS]:
        gen = OUT / ('gen-' + level)
        diag = json.loads((gen / 'generic-aot-report.json').read_text())['diagnostics']
        code = '\n'.join(f.read_text() for f in gen.glob('*.cpp'))
        assert code.count('template<class DiagnosticScope>') == diag['split_bodies']
        assert code.count('_impl<leanclr::codegen::InactiveAotScope>') == diag['split_bodies']
        assert code.count('diagnostics::AotScope') == diag['bodies']
        if level in ('OFF', 'compact'):
            assert diag['split_bodies'] == 0
        elif level == 'filtered':
            assert diag['split_bodies'] == diag['bodies'] == 1
        else:
            assert 0 < diag['split_bodies'] < diag['bodies']
        ctor = code.split('// Method: System.Void Benchmarks/Box::.ctor()', 1)[1].split('\n}', 1)[0]
        assert '___diag.site(' not in ctor
        assert ('AotRootScope' in ctor) == (level == 'nullchecks')
        assert not re.search(r'Benchmarks_DiagCatch_\w+_impl\(', code)
        if level == 'FULL':
            assert re.search(r'Benchmarks_Calls_\w+_impl\(', code)
            assert re.search(r'LEANCLR_CODEGEN_NOINLINE .*Benchmarks_Step_\w+\(uint32_t __p0\) noexcept\n{', code)

    def trace(level, case):
        path = OUT / f'check-{level}-{case}.lctrace'
        row = invoke('aot', level, 'events', case, 7, expected[case], path)
        with path.open('rb') as fp:
            data = decode(fp, True)
        assert not row['dropped'] and data['summary']['calls'] == row['calls']
        return data['nodes']

    for case in ['Calls', 'Allocation', 'Virtual', 'Interface', 'Delegate', 'Generic', 'ByRef',
                 'Struct', 'DiagMixed', 'DiagEdges', 'EhThrow']:
        normal = trace('FULL', case)
        compact = trace('compact', case)
        fields = ['parent', 'name', 'token', 'backend', 'caller_offset', 'calls', 'errors', 'partial',
                  'handoffs', 'allocated', 'self_bytes', 'body']
        assert [[node[k] for k in fields] for node in normal] == [[node[k] for k in fields] for node in compact], case
        if case == 'Allocation':
            for nodes in [normal, trace('nullchecks', case), trace('protocols', case)]:
                assert [n['calls'] for n in nodes] == [1, 7, 7, 7]
                assert '::NewBox(' in nodes[1]['name'] and nodes[1]['self_bytes'] == 7*24
                assert 'Box::.ctor(' in nodes[2]['name'] and nodes[2]['caller_offset'] == 0
                assert [n['parent'] for n in nodes] == [0, 1, 2, 1]
    nodes = trace('filtered', 'DiagMixed')
    assert [n['backend'] for n in nodes] == ['interp', 'aot'] and '::DiagLeaf' in nodes[1]['name']
    assert [n['calls'] for n in nodes] == [7, 7]


def verify():
    import io
    import sys
    sys.path.insert(0, str(ROOT / 'src/tools/leandiag'))
    from leandiag import decode
    expected = oracle(dict.fromkeys(CASES, 7))
    verify_specializations(expected, decode)
    for engine in ENGINES:
        for level, mode in MODES + [('FULL', 'events')]:
            for case in ('DiagMixed', 'DiagEdges', 'Calls', 'EhThrow', 'Allocation'):
                path = OUT / f'{engine}-{level}-{mode}-{case}.lctrace' if mode != 'idle' else None
                row = invoke(engine, level, mode, case, 7, expected[case], path)
                if not path:
                    continue
                data = decode(io.BytesIO(path.read_bytes()), True)
                assert not row['dropped'] and data['summary']['calls'] == row['calls']
                nodes = data['nodes']
                if mode == 'counters':
                    assert not nodes
                    continue
                if case == 'DiagMixed':
                    assert [n['backend'] for n in nodes] == (['aot', 'interp', 'aot'] if engine == 'aot' else ['interp']*3)
                    assert [n['calls'] for n in nodes] == [1, 7, 7]
                    assert [n['parent'] for n in nodes] == [0, 1, 2]
                    assert len({n['mvid'] for n in nodes}) == 1 and int(nodes[0]['mvid'].replace('-', ''), 16)
                if case == 'DiagEdges':
                    catch, = [n for n in nodes if '::DiagCatch' in n['name']]
                    assert catch['calls'] == 1 and catch['errors'] == 0 and catch['handoffs'] == row['handoffs']
                    assert sum(n['calls'] for n in nodes if '::DiagRecursive' in n['name']) == 8
                    assert len({n['name'] for n in nodes if '::DiagEcho' in n['name']}) == 2
                for node in nodes:
                    for total, own in [('inclusive_ns', 'self_ns'), ('allocated', 'self_bytes')]:
                        assert node[total] == node[own] + sum(k[total] for k in nodes if k['parent'] == node['id'])
                if mode == 'events':
                    events = data['events']
                    assert sum(r['event'] == 'enter' for r in events) == row['calls']
                    assert sum(r['event'] == 'exit' for r in events) == row['calls']
    path = OUT / 'protocols.lctrace'
    invoke('aot', 'protocols', 'events', 'DiagEdges', 7, expected['DiagEdges'], path)
    shared = decode(io.BytesIO(path.read_bytes()), True)
    echoes = [n for n in shared['nodes'] if '::DiagEcho' in n['name']]
    assert len(echoes) == 2 and {n['name'].split('<')[-1] for n in echoes} == {'String>', 'Object>'}
    assert echoes[0]['body'] == echoes[1]['body'] != 0 and shared['summary']['handoffs'] == 1
    raw = (OUT / 'aot-FULL-events-DiagEdges.lctrace').read_bytes()
    for invalid in (raw[:-1], b'bad' + raw[3:], raw[:100] + bytes([raw[100] ^ 1]) + raw[101:],
                    raw[:12] + b'\x01' + raw[13:], raw[:4] + b'\x02' + raw[5:]):
        try:
            decode(io.BytesIO(invalid))
        except ValueError:
            continue
        raise AssertionError('accepted damaged trace')
    print('Trace and boundary checks passed', flush=True)


def measure(engine, mask):
    if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(-1), mask):
        raise OSError('Cannot set CPU affinity')
    counts = {case: (80000 if case in ('Boxing', 'Allocation', 'NewArray', 'EhThrow', 'DiagMixed',
                                       'Calls', 'Virtual', 'Delegate', 'Struct', 'Generic', 'Interface')
                     else 400000) for case in CASES}
    counts['DiagEdges'] = 7
    short = dict.fromkeys(CASES, 2000)
    short['DiagEdges'] = 7
    expected, short_expected = oracle(counts), oracle(short)
    rng = random.Random(3917)
    tasks = [(c, False) for c in CASES[:-1]]
    tasks.extend((c, True) for c in ['Calls', 'DiagMixed', 'Field', 'Allocation'])
    with (OUT / f'samples-{engine}.csv').open('w', newline='') as fp:
        writer = None
        for round_no in range(9):
            rng.shuffle(tasks)
            for case, small in tasks:
                modes = MODES
                if small:
                    modes = [('OFF', 'idle'), ('FULL', 'instrument'), ('FULL', 'events')]
                n, checksum = (short[case], short_expected[case]) if small else (counts[case], expected[case])
                for level, mode in rng.sample(modes, len(modes)):
                    result = invoke(engine, level, mode, case, n, checksum)
                    assert not result['dropped'], result
                    sample = dict(round=round_no, engine=engine, level=level, mode=mode, short=int(small), **result)
                    if writer is None:
                        writer = csv.DictWriter(fp, fieldnames=list(sample))
                        writer.writeheader()
                    writer.writerow(sample)
            fp.flush()
            print(engine, 'round', round_no+1, flush=True)


def benchmark():
    # Separate physical cores on the Win64 reference machine. Each engine's
    # comparison always uses the same core, including its own OFF baseline.
    from concurrent.futures import ProcessPoolExecutor
    with ProcessPoolExecutor(max_workers=3) as pool:
        list(pool.map(measure, ENGINES, [4, 16, 64]))


def summary():
    from collections import defaultdict
    groups = defaultdict(list)
    for engine in ENGINES:
        with (OUT / f'samples-{engine}.csv').open() as fp:
            for r in csv.DictReader(fp):
                assert r['engine'] == engine
                groups[engine, r['short'], r['workload'], r['level'], r['mode']].append(r)
    assert len(groups) == len(ENGINES)*(27*len(MODES) + 4*3)
    sizes = {}
    with (OUT / 'summary.csv').open('w', newline='') as fp:
        writer = csv.writer(fp)
        writer.writerow(['engine', 'short', 'workload', 'level', 'mode', 'iterations', 'ns_per_op', 'mad',
                         'delta_percent', 'session_bytes', 'heap_delta', 'aligned_bytes', 'calls', 'nodes',
                         'peak_depth', 'handoffs', 'errors', 'text_bytes', 'exe_bytes'])
        for key, rows in sorted(groups.items()):
            engine, short, _, level, mode = key
            assert len(rows) == 9
            baseline = groups[key[:3]+('OFF', 'idle')]
            values = [float(r['ns_per_op']) for r in rows]
            med = statistics.median(values)
            base = statistics.median(float(r['ns_per_op']) for r in baseline)
            assert all(r['used_bytes_delta'] == baseline[0]['used_bytes_delta'] for r in rows), key
            assert all(r['dropped'] == '0' for r in rows)
            fields = ['session_bytes', 'used_bytes_delta', 'alloc', 'calls', 'nodes', 'peak_depth', 'handoffs', 'errors']
            assert all(len({r[f] for r in rows}) == 1 for f in fields), key
            path = exe(engine, level)
            if path not in sizes:
                sizes[path] = text_size(path), path.stat().st_size
            writer.writerow([*key, rows[0]['iterations'], med,
                             round(statistics.median(abs(x-med) for x in values), 6),
                             round((med/base-1)*100, 3), *(rows[0][f] for f in fields),
                             *sizes[path]])


def compare_aot():
    """Use the same managed DLL on both builds. Stage old hosts before rebuilding."""
    if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(-1), 4):
        raise OSError('Cannot set CPU affinity')
    levels = ['before-OFF', 'before-FULL', 'OFF', 'FULL', 'compact']
    counts = dict.fromkeys(CASES, 1600000)
    for name in ('Allocation', 'NewArray', 'Boxing', 'DiagMixed', 'EhThrow'):
        counts[name] = 160000
    counts['DiagEdges'] = 7
    expected = oracle(counts)
    rng = random.Random(3251)
    tasks = CASES[:-1]
    with (OUT / 'aot-comparison.csv').open('w', newline='') as fp:
        writer = csv.writer(fp)
        writer.writerow(['workload', 'iterations', 'round', *levels])
        for index in range(9):
            rng.shuffle(tasks)
            for case in tasks:
                results = {level: invoke('aot', level, 'idle', case, counts[case], expected[case])
                           for level in rng.sample(levels, len(levels))}
                assert len({r['used_bytes_delta'] for r in results.values()}) == 1, case
                writer.writerow([case, counts[case], index, *(results[l]['ns_per_op'] for l in levels)])
            fp.flush()
            print('AOT comparison round', index + 1, flush=True)


def compare_basic():
    """Isolate the MSVC counters-only build from concurrent benchmark workers."""
    if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(-1), 4):
        raise OSError('Cannot set CPU affinity')
    counts = {case: 120000 if case in ('Allocation', 'NewArray', 'Boxing', 'EhThrow') else 600000 for case in CASES}
    counts['DiagEdges'] = 7
    expected = oracle(counts)
    rng = random.Random(981)
    tasks = NAMES.copy()
    with (OUT / 'basic-comparison.csv').open('w', newline='') as fp:
        writer = csv.writer(fp)
        writer.writerow(['workload', 'iterations', 'round', 'OFF', 'LITE', 'LITE_counters'])
        for index in range(9):
            rng.shuffle(tasks)
            for case in tasks:
                results = {(level, mode): invoke('msvc', level, mode, case, counts[case], expected[case])
                           for level, mode in rng.sample(MODES[:3], 3)}
                assert len({r['used_bytes_delta'] for r in results.values()}) == 1, case
                writer.writerow([case, counts[case], index, *(results[k]['ns_per_op'] for k in MODES[:3])])
            fp.flush()


def recheck():
    # Longer single-engine runs for the largest deviations in the first sweep.
    cases = [('msvc', 'Field', 1000000), ('msvc', 'Calls', 1000000), ('clang', 'Calls', 1000000),
             ('aot', 'StaticField', 8000000), ('aot', 'Boxing', 160000), ('aot', 'Allocation', 160000)]
    counts = dict.fromkeys(CASES, 7)
    counts.update({case: n for _, case, n in cases})
    expected = oracle(counts)
    rng = random.Random(8221)
    with (OUT / 'recheck.csv').open('w', newline='') as fp:
        writer = csv.writer(fp)
        writer.writerow(['engine', 'workload', 'iterations', 'round', 'level', 'mode', 'ns_per_op'])
        for index in range(15):
            rng.shuffle(cases)
            for engine, case, n in cases:
                mask = dict(msvc=4, clang=16, aot=64)[engine]
                if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(-1), mask):
                    raise OSError('Cannot set CPU affinity')
                for level, mode in rng.sample([MODES[i] for i in (0, 1, 2, 6)], 4):
                    row = invoke(engine, level, mode, case, n, expected[case])
                    assert not row['dropped']
                    writer.writerow([engine, case, n, index, level, mode, row['ns_per_op']])


def build():
    # Use the x64 VS developer shell. CLANG_CL selects a specific Clang toolchain.
    generate()
    for level in [*LEVELS, 'protocols', 'LITE']:
        native = OUT / level
        diag = level if level in LEVELS else 'FULL'
        if level == 'LITE':
            diag = 'BASIC'
        stack = '-DLEANCLR_BASIC_STACK=' + ('ON' if level == 'BASIC' else 'OFF')
        gen = str(OUT / ('gen-' + ('OFF' if level == 'LITE' else level)))
        run(['cmake', '-S', SOURCE, '-B', native, '-A', 'x64', '-DLEANCLR_DIAGNOSTICS=' + diag,
             '-DLEANCLR_ENABLE_PROFILE=' + ('ON' if level == 'protocols' else 'OFF'),
             '-DLEANCLR_BENCH_DIAGNOSTIC_VARIANTS=' + ('ON' if level == 'FULL' else 'OFF'),
             stack, '-DLEANCLR_BENCH_GENERATED_DIR=' + gen], 'configure-' + level)
        targets = ['il-aot', 'il-interp', 'diag-api']
        if diag == 'FULL':
            targets.append('diag-recorder')
        if level == 'FULL':
            targets.extend('il-' + v for v in VARIANTS)
        run(['cmake', '--build', native, '--config', 'Release', '--target', *targets, '--parallel', '6'],
            'build-' + level)
        run(['ctest', '--test-dir', native, '-C', 'Release', '--output-on-failure'], 'api-' + level)
        if level == 'protocols':
            continue
        native = OUT / ('clang-' + level)
        cc = os.environ.get('CLANG_CL', 'clang-cl')
        run(['cmake', '-S', SOURCE, '-B', native, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
             '-DCMAKE_CXX_COMPILER=' + cc, '-DCMAKE_C_COMPILER=' + cc, '-DLEANCLR_DIAGNOSTICS=' + diag,
             stack, '-DLEANCLR_BENCH_GENERATED_DIR=' + gen], 'configure-clang-' + level)
        run(['cmake', '--build', native, '--target', 'il-interp', '-j', '6'], 'build-clang-' + level)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--skip-build', action='store_true')
    parser.add_argument('--verify-only', action='store_true')
    parser.add_argument('--summary', action='store_true')
    parser.add_argument('--recheck', action='store_true', help='serial repeat on existing binaries')
    parser.add_argument('--compare-aot', action='store_true', help='interleave archived and current idle hosts')
    parser.add_argument('--compare-basic', action='store_true', help='repeat MSVC BASIC separately')
    args = parser.parse_args()
    if args.compare_basic:
        compare_basic()
    elif args.compare_aot:
        compare_aot()
    elif args.recheck:
        recheck()
    elif args.summary:
        summary()
    else:
        if not args.skip_build:
            build()
        verify()
        if not args.verify_only:
            benchmark()
            summary()
