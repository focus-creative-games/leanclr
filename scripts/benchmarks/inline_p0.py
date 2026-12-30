"""Measure generated Mono getters on Win64. See docs/performance/inline-p0-win64.md."""
import argparse
import csv
import json
import os
from pathlib import Path
import random
import re
import shutil
import statistics
import subprocess

from instruction_passes import BCL, DEPS, ROOT, SOURCE, TOOL

OUT = Path(os.getenv('P0_OUT', ROOT / 'out/inline-p0')).resolve()
STAGE = OUT / 'managed'
# Mono type, arity, property method, setup expression, tested expression
CASES = {
    'Count': ('Collections.Generic.List', 1, 'get_Count', 'new List<int>(new int[k])', 'a[j].Count'),
    'Item': ('Collections.Generic.List', 1, 'get_Item', 'new List<int>(new int[]{k, k+1, k+2, k+3})', 'a[j][j & 3]'),
    'Has': ('Nullable', 1, 'get_HasValue', 'k % 3 == 0 ? (int?)null : k', 'a[j].HasValue ? 1 : 0'),
    'Default': ('Nullable', 1, 'GetValueOrDefault', 'k % 3 == 0 ? (int?)null : k', 'a[j].GetValueOrDefault()'),
    'Length': ('Memory', 1, 'get_Length', 'new Memory<int>(new int[k])', 'a[j].Length'),
    'Value': ('Collections.Generic.KeyValuePair', 2, 'get_Value', 'new KeyValuePair<int,int>(i,k)', 'a[j].Value'),
}


def run(*args, cwd=ROOT, log=None):
    with (OUT / (log + '.log')).open('wb') if log else open(os.devnull, 'wb') as f:
        result = subprocess.run(args, cwd=cwd, stdout=f, stderr=subprocess.STDOUT)
        if result.returncode:
            raise RuntimeError(f'{args[0]} exited with {result.returncode}, see {f.name}')


def generate():
    STAGE.mkdir(exist_ok=True, parents=True)
    for dep in DEPS:
        shutil.copy2(BCL / (dep + '.dll'), STAGE)
    source = 'using System; using System.Collections.Generic; public static class Benchmarks {\n'
    types = {}
    for name, (typ, arity, method, init, expr) in CASES.items():
        types.setdefault(f'System.{typ}`{arity}', []).append(method)
        t = typ.split('.')[-1] + ('<int>' if arity == 1 else '<int,int>')
        source += f"""
    public static uint {name}(int n, uint seed)
    {{
        var a = new {t}[64];
        for (int i = 0; i < 64; ++i)
        {{
            int k = 1 + (int)((i * 13 + seed) & 31);
            a[i] = {init};
        }}
        uint sum = 0;
        for (int i = 0; i < n; ++i)
        {{
            int j = (i + (int)seed) & 63;
            sum += (uint)({expr});
        }}
        return sum;
    }}
"""
    cs = OUT / 'Methods.cs'
    cs.write_text(source + '}\n')
    csc = Path(os.environ['WINDIR']) / 'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
    run(csc, '/nologo', '/noconfig', '/optimize+', '/nostdlib+', '/r:' + str(BCL / 'mscorlib.dll'),
        '/target:library', '/out:' + str(STAGE / 'AotBaseline.dll'), cs, log='csc')
    rules = OUT / 'rules.xml'
    rules.write_text('<aot><assembly fullname="AotBaseline" aot="1"/><assembly fullname="mscorlib" aot="0">' +
                     ''.join(f'<type fullname="{t}" aot="0">' +
                             ''.join(f'<method name="{m}" aot="1"/>' for m in methods) +
                             '</type>' for t, methods in types.items()) + '</assembly></aot>')
    for mode in 'AB':
        run('dotnet', TOOL / 'LeanAOT.dll', '-d', STAGE, '-d', BCL, '-a', 'AotBaseline',
            *(['-a', 'mscorlib'] if mode == 'B' else []), '-o', OUT / mode,
            '--leanaot-aot-rule-file', rules if mode == 'B' else SOURCE / 'aot.xml',
            '--leanaot-disable-inline-calls', log='gen-' + mode)
    report = json.loads((OUT / 'B/generic-aot-report.json').read_text())
    assert report['generic_body_count'] == len(CASES)
    unselected = (OUT / 'A' / CALLER).read_text()
    for _, _, method, _, _ in CASES.values():
        site = unselected.split('::' + method + '(', 1)[1].split('// IL_', 1)[0]
        assert 'leanclr_generated_direct_call_bridge_' in site, method

CALLER = 'AotBaseline.method_body_part1.cpp'
CALLEE = 'generic_methods_part0.cpp'


def variants():
    # Keep independent registration targets. Clone the six definitions privately for D/E.
    code = (OUT / 'B' / CALLER).read_text()
    generic = (OUT / 'B' / CALLEE).read_text()
    bodies = re.findall(r'^leanclr::RtResult<\w+> ((?:bool|int)mscorlib_\w+?)\(.*?^\}', generic, re.M | re.S)
    targets = [sym for sym in bodies if not sym.endswith('_virtual')]
    assert len(targets) == 6
    head = generic[generic.index('leanclr::RtResultVoid leanclr_generated_direct_call_bridge_'):].split('// Method:')[0]
    head += generic[generic.index('struct intmscorlib_'):].split('// Method:')[0].replace('intmscorlib_', 'private_intmscorlib_')
    for mode in 'DEFG':
        dest = OUT / mode
        dest.mkdir(exist_ok=True)
        text = code
        header = head
        for sym in targets:
            body = re.search(r'^leanclr::RtResult<\w+> ' + sym + r'\(.*?^\}', generic, re.M | re.S)[0]
            site = re.search(r'^        ___aot_roots.assign\([^\n]+\n        leanclr::vm::poll\(\);\n        int32_t (\w+);\n        LEANCLR_CODEGEN_GOTO_ASSIGN_OR_THROW_ON_ERROR\(\w+, ' +
                             sym + r'\(\((\w+)\*\)\((\w+)\), (.*)$', text, re.M)
            assert site, sym
            if mode != 'F':
                if mode == 'G' and '_get_Item_' in sym:
                    # Only ThrowHelper can call managed code in this exact body.
                    # Keep caller roots and metadata initialization unchanged.
                    scope = body[body.index('    uintptr_t ___aot_root_buffer'):body.index('    LEANCLR_CODEGEN_ASSUME')]
                    assert body.count('___aot_roots.assign({});') == 1
                    body = body.replace(scope, '').replace('___aot_roots.assign({});', scope + '___aot_roots.assign({});')
                header += ('static inline ' if mode == 'D' else 'static __forceinline ') + body.replace(sym, 'private_' + sym) + '\n'
                replacement = site[0].replace(sym, 'private_' + sym)
                if mode == 'G' and '_get_Item_' not in sym:
                    assert '___aot_roots.assign' in replacement.splitlines()[0]
                    replacement = replacement.split('\n', 2)[2]
            else:
                # Hand-written fast path for the exact fixture types, with the original slow path on a bad index.
                var, typ, arg, args = site.groups()
                obj = f'(({typ}*)({arg}))'
                field = '__field_0' if '_get_HasValue_' in sym else '__field_1'
                expr = obj + ('->__field_2 & 0x7fffffff' if '_get_Length_' in sym else '->' + field)
                if '_get_Item_' in sym:
                    index = args.split(',')[0]
                    root, poll, decl, call = site[0].splitlines()
                    replacement = f"""{decl}
        if ((uint32_t){index} < (uint32_t){expr})
            {var} = leanclr::codegen::get_array_element_data_at<int32_t>({obj}->__field_0, {index});
        else {{
            {root.strip()}
            {poll.strip()}
            {call.strip()}
        }}"""
                else:
                    replacement = f'        int32_t {var} = {expr};'
            text = text.replace(site[0], replacement)
        if mode != 'F':
            (dest / 'bodies.inl').write_text(header)
            start = text.index('struct uintAotBaseline_Benchmarks_')
            text = text[:start] + '#include "bodies.inl"\n' + text[start:]
        (dest / CALLER).write_text(text)
        run(ROOT / 'tools/clang-format/clang-format.exe', '-i', dest / CALLER,
            *([dest / 'bodies.inl'] if mode != 'F' else []), log='format-' + mode)


def build(cc, production=None):
    clang = cc == 'clang-cl'
    base = OUT / cc
    flags = ['/nologo', '/std:c++17', '/MD', '/DNDEBUG', '/DBENCH_AOT=1', '/DLEANCLR_STATIC=1',
             '/DLEANCLR_GC_MARK_SWEEP=1', '/EHsc', '/bigobj', '/utf-8', '/I' + str(ROOT / 'src/runtime')]
    flags += ['/clang:-O3', '/W0'] if clang else ['/O2', '/Ob2']
    linker = [os.getenv('LLD_LINK', 'lld-link')] if clang else ['link']
    for mode in production or 'ABCDEFG':
        folder = base / mode
        folder.mkdir(exist_ok=True)
        src = OUT / (mode if production else ('A' if mode == 'A' else 'B'))
        inputs = list(sorted(src.glob('*.cpp'))) + [SOURCE / 'main.cpp']
        if mode == 'C':
            inputs = [src / CALLER, src / CALLEE]
        if not production and mode in 'DEFG':
            inputs = [OUT / mode / CALLER]
        extra = (['/clang:-flto=full'] if clang else ['/GL']) if mode == 'C' else []
        run(cc, *flags, *extra, '/I' + str(src), '/c', *inputs, cwd=folder, log=cc + mode)
        objects = {p.name: p for p in (base / 'B').glob('*.obj')} if not production and mode not in 'AB' else {}
        objects.update({p.name: p for p in folder.glob('*.obj')})
        run(*linker, '/nologo', '/incremental:no', '/opt:ref', '/opt:noicf', '/map:bench.map', '/out:bench.exe',
            *(['/ltcg'] if mode == 'C' and not clang else []), *objects.values(), base / 'runtime/leanclr.lib',
            'bcrypt.lib', 'kernel32.lib', 'advapi32.lib', 'user32.lib', 'ws2_32.lib', 'shell32.lib', 'crypt32.lib', 'iphlpapi.lib',
            cwd=folder, log=cc + mode + '-link')
        print('Linked', cc, mode, flush=True)


def expected(case, n, seed):
    def op(i):
        j = (i + seed) & 63
        k = 1 + ((j * 13 + seed) & 31)
        if case == 'Item':
            return k + (j & 3)
        if case == 'Has':
            return int(k % 3 != 0)
        if case == 'Default' and k % 3 == 0:
            return 0
        return k
    q, r = divmod(n, 64)
    return (q * sum(map(op, range(64))) + sum(map(op, range(r)))) & 0xffffffff


def measure(modes='ABCDEFG'):
    import ctypes
    kernel = ctypes.WinDLL('kernel32')
    kernel.GetCurrentProcess.restype = ctypes.c_void_p
    kernel.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    if not kernel.SetProcessAffinityMask(kernel.GetCurrentProcess(), 1 << int(os.getenv('P0_CPU', '4'))):
        raise OSError('Failed to pin to selected CPU')
    rng = random.Random(1839)
    tests = [(cc, mode, case) for cc in ('cl', 'clang-cl') for mode in modes for case in CASES]
    with (OUT / 'samples.jsonl').open('w') as out:
        for trial in range(-1, 11):
            rng.shuffle(tests)
            for cc, mode, case in tests:
                n, seed = (137, 29) if trial < 0 else (8388608 if mode == 'A' else 33554432, 7)
                row = json.loads(subprocess.check_output([OUT / cc / mode / 'bench.exe', STAGE, case, str(n), str(seed)]))
                assert int(row['checksum']) == expected(case, n, seed) and row['entry'] == 'aot' and not row['gc_count_delta'], row
                print(json.dumps(dict(cc=cc, mode=mode, trial=trial, **row)), file=out)
            out.flush()
            print(trial, flush=True)


def disassemble(modes='ABCDEFG'):
    for cc in ('cl', 'clang-cl'):
        for mode in modes:
            folder = OUT / cc / mode
            syms = {}
            for line in (folder / 'bench.map').read_text(errors='replace').splitlines():
                parts = line.split()
                if len(parts) > 3 and parts[0].startswith('0001:') and re.fullmatch('[0-9a-fA-F]{16}', parts[2]):
                    syms[int(parts[2], 16)] = parts[1].split('@@')[0].lstrip('?')
            entries = {addr: sym.split('_')[2] for addr, sym in syms.items()
                       if re.fullmatch(r'uintAotBaseline_Benchmarks_\w+_06[0-9a-fA-F]{6}_\w{32}', sym)}
            assert set(entries.values()) == set(CASES), (folder, entries)
            ends = {a: min(b for b in syms if b > a) for a in entries}
            asm = subprocess.check_output(['llvm-objdump', '-d', '--no-show-raw-insn', '--x86-asm-syntax=intel',
                                           '--start-address=' + hex(min(entries)), '--stop-address=' + hex(max(ends.values())),
                                           folder / 'bench.exe'], text=True)
            for start, case in entries.items():
                lines = []
                for line in asm.splitlines():
                    m = re.match(r'\s*([0-9a-f]+):\s+(.+)', line)
                    if m and start <= int(m[1], 16) < ends[start]:
                        instr = m[2].split(' <')[0]
                        call = re.match(r'call\s+0x([0-9a-f]+)', instr)
                        if call:
                            instr += '  ' + syms.get(int(call[1], 16), '?')
                        lines.append(m[1] + '  ' + instr)
                (folder / (case + '.asm')).write_text('\n'.join(lines) + '\n')


def summary(modes='ABCDEFG'):
    rows = [json.loads(s) for s in (OUT / 'samples.jsonl').read_text().splitlines()]
    assert len(rows) == 2 * len(modes) * len(CASES) * 12
    with (OUT / 'timings.csv').open('w', newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['compiler', 'case', 'mode', 'iterations', 'checksum'] + [f'ns_{i}' for i in range(11)])
        for cc in ('cl', 'clang-cl'):
            for case in CASES:
                for mode in modes:
                    group = [r for r in rows if r['cc'] == cc and r['workload'] == case and r['mode'] == mode]
                    assert [r['trial'] for r in group] == list(range(-1, 11))
                    writer.writerow([cc, case, mode, group[1]['iterations'], group[1]['checksum']] +
                                    [r['ns_per_op'] for r in group[1:]])
    for cc in ('cl', 'clang-cl'):
        for case in CASES:
            values = []
            for mode in modes:
                data = [r['ns_per_op'] for r in rows if r['cc'] == cc and r['workload'] == case and r['mode'] == mode and r['trial'] >= 0]
                median = statistics.median(data)
                mad = statistics.median(abs(x - median) for x in data)
                values.append(f'{median:.3f}({100*mad/median:.1f}%)')
            print(cc, case, *values)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reuse', action='store_true', help='Remeasure existing executables')
    parser.add_argument('--summary', action='store_true', help='Summarize existing measurements only')
    args = parser.parse_args()
    if not args.summary:
        if not args.reuse:
            if OUT.exists() and any(OUT.iterdir()):
                parser.error('Set P0_OUT to a fresh directory or use --reuse to avoid mixing generated files')
            OUT.mkdir(parents=True, exist_ok=True)
            os.environ['MSBuildEnableWorkloadResolver'] = 'false'
            os.environ['DOTNET_CLI_TELEMETRY_OPTOUT'] = '1'
            run('dotnet', 'build', ROOT / 'src/leanaot/LeanAOT/LeanAOT.csproj', '-c', 'Release', '-p:Platform=AnyCPU', log='tool')
            generate()
            variants()
            for compiler in ('cl', 'clang-cl'):
                run('cmake', '-S', SOURCE, '-B', OUT / compiler, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                    '-DCMAKE_C_COMPILER=' + compiler, '-DCMAKE_CXX_COMPILER=' + compiler,
                    '-DLEANCLR_BENCH_GENERATED_DIR=' + str(OUT / 'A'), log=compiler + '-configure')
                run('cmake', '--build', OUT / compiler, '--target', 'leanclr', '-j', '12', log=compiler + '-runtime')
                build(compiler)
        disassemble()
        measure()
    summary()
