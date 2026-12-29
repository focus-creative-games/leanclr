"""Compare built-in registration names with LeanAOT bindings before compiling probes."""
import json
import os
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = ROOT / 'src/runtime'
CORE = (RUNTIME / 'bcl/coreclr-net10').exists()
API = ROOT / 'src/leanaot/LeanAOT'
if CORE:
    API /= 'runtime-apis/coreclr-net10'

# Registration tables use adjacent C++ literals for long signatures. Keep the
# literal contents intact while stripping comments, including commented entries.
TOKEN = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', re.S)
ENTRY = re.compile(r'(?:\{|register_(?:internal_call|intrinsic)\()\s*'
                   r'((?:"(?:\\.|[^"\\])*"\s*)+),\s*([^,{};]+),')


def registered(source):
    source = TOKEN.sub(lambda m: m[0] if m[0].startswith('"') else ' ', source)
    for match in ENTRY.finditer(source):
        name = ''.join(re.findall(r'"([^"]*)"', match[1]))
        if '::' in name:
            yield name


def inventory():
    folders = [RUNTIME / 'bcl/coreclr-net10'] if CORE else [
        RUNTIME / sub for sub in ('icalls', 'intrinsics', 'bcl/mono', 'pinvokes')]
    names = {}
    for folder in folders:
        for path in sorted(folder.rglob('*.cpp')):
            for name in registered(path.read_text(encoding='utf-8-sig')):
                names[name] = path.relative_to(ROOT).as_posix()
    return names


def bindings():
    result = {}
    for kind in ('icalls', 'intrinsics'):
        entries = json.loads((API / (kind + '.json')).read_text(encoding='utf-8-sig'))
        for row in entries:
            name = row['name']
            if not row['func'] or not (RUNTIME / row['header']).is_file():
                raise ValueError(f'Incomplete {kind} binding: {name}')
            result.setdefault(name, (kind, row['func']))
    return result


def missing(names, entries):
    return {name for name in names if name not in entries and name.partition('(')[0] not in entries}


def validate_inventory(names, entries, exceptions):
    absent = missing(names, entries)
    documented = {name for group in exceptions.values() for name in group}
    errors = [f'{names[n]}: missing direct binding for {n}' for n in sorted(absent - documented)]
    errors.extend(f'Remove stale exception: {n}' for n in sorted(documented - absent))
    if errors:
        raise ValueError('\n'.join(errors))


def verify_calls(output, targets, entries):
    probes = json.loads((output / 'probes.json').read_text())
    unmatched = targets - probes.keys() - {name.partition('(')[0] for name in probes}
    if unmatched:
        raise ValueError(f'Missing BCL signatures: {sorted(unmatched)}')
    bodies = {}
    for source in (output / 'generated').glob('DirectCalls.method_body_part*.cpp'):
        for method in source.read_text(encoding='utf-8-sig').split('// Method: ')[1:]:
            head, _, body = method.partition('\n')
            if ' Tests.DirectCalls::' in head:
                bodies[head.split(' Tests.DirectCalls::')[1].partition('(')[0]] = body.partition('\n}')[0]
    for name, probe in probes.items():
        key = name if name in entries else name.partition('(')[0]
        ns, fn = entries[key]
        call = 'invoke_runtime_api' if CORE else 'invoke_native'
        expected = f'{call}(&leanclr::{ns}::{fn.partition("{returnType}")[0]}'
        pattern = re.escape(expected) + ('' if '{returnType}' in fn else r'(?=\s*[,)])')
        if not re.search(pattern, bodies.get(probe, '')):
            raise ValueError(f'{name}: {probe} did not directly call {ns}::{fn}')
    print(f'Checked {len(probes)} generated call sites')


if __name__ == '__main__':
    import argparse
    import tempfile
    import subprocess
    import sys

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime', type=Path, help='Directory containing System.Private.CoreLib.dll')
    parser.add_argument('--full', action='store_true', help='Build with the full CoreCLR execution profile')
    parser.add_argument('--inventory-only', action='store_true')
    args = parser.parse_args()
    entries = bindings()
    names = inventory()
    exceptions = json.loads((ROOT / 'src/tests/direct-calls/non-direct.json').read_text(encoding='utf-8'))
    validate_inventory(names, entries, exceptions)
    print(f'Checked {len(names)} distinct runtime registration names')
    if args.inventory_only:
        raise SystemExit(0)

    if CORE:
        for source in (RUNTIME / 'bcl/coreclr-net10').rglob('*.cpp'):
            if source.name != 'registrations.cpp' and re.search(r'getenv\s*\(\s*"LEANCLR_\w+_TRACE"', source.read_text(encoding='utf-8-sig')):
                raise ValueError(f'Trace flags must be read at runtime startup: {source}')
        subprocess.run([sys.executable, 'scripts/dotnet10/runtime-bindings.py', '--check'], cwd=ROOT, check=True)
        if not args.runtime:
            parser.error('CoreCLR checks require --runtime')
        runtime = args.runtime.resolve()
        modules = [name for name in json.loads((API / 'profile.json').read_text())['coreLibraryModules']
                   if name != 'LeanCLR']
    else:
        runtime = ROOT / 'src/libraries/mono-4.5'
        modules = ['mscorlib', 'System', 'System.Core', 'System.Configuration']
    build_root = ROOT / 'out/direct-check'
    build_root.mkdir(parents=True, exist_ok=True)
    # Never accept generated code left by a previous run.
    workspace = tempfile.TemporaryDirectory(dir=build_root)
    output = Path(workspace.name)
    generated = output / 'generated'
    targets = set((ROOT / 'src/tests/direct-calls/direct-tests.txt').read_text().splitlines())
    if not targets or targets - entries.keys():
        raise ValueError(f'Invalid probe targets: {sorted(targets - entries.keys())}')
    (output / 'targets.txt').write_text('\n'.join(sorted(targets)), encoding='utf-8')

    def run(*command):
        subprocess.run(list(map(str, command)), cwd=ROOT, check=True)

    run('dotnet', 'run', '--project', 'src/tests/direct-calls/DirectCallsFixture.csproj', '-c', 'Release',
        '--', runtime, output, *modules)
    run('dotnet', 'build', 'src/leanaot/LeanAOT/LeanAOT.csproj', '-c', 'Release')
    # Exercise a real cross-assembly first access, separately from synthetic probes.
    sdk = subprocess.check_output(['dotnet', '--list-sdks'], text=True).splitlines()[-1]
    version, path = sdk.split(' [', 1)
    compiler = Path(path.rstrip(']')) / version / 'Roslyn/bincore/csc.dll'
    refs = ['System.Private.CoreLib', 'System.Runtime', 'System.Threading', 'System.Collections', 'System.Linq', 'System.Security.Cryptography'] if CORE else ['mscorlib']
    flags = ['/unsafe', '/noconfig', '/nostdlib', '/nologo', '/target:library', '/optimize+']
    if not CORE:
        flags.append('/define:MONO')
    for assembly in ('Registration', 'Consumer'):
        run('dotnet', compiler, *flags, *(f'/r:{runtime}/{lib}.dll' for lib in refs),
            f'/out:{output}/{assembly}.dll', f'src/tests/initializer/{assembly}.cs')
        flags.append(f'/r:{output}/{assembly}.dll')
    profile = ['--leanaot-runtime-api-profile', 'coreclr-net10'] if CORE else []
    run('dotnet', 'out/dotnet/LeanAOT/Release/net8.0/LeanAOT.dll', *profile,
        '-d', output, '-d', runtime, '-a', 'DirectCalls', '-a', 'Consumer', '-a', 'Registration', '-o', generated)
    verify_calls(output, targets, entries)
    consumer = ''.join(path.read_text(encoding='utf-8-sig') for path in generated.glob('Consumer.method_body_part*.cpp'))
    for op in ('copy_value', 'subtract'):
        if f'SystemRuntimeCompilerServicesUnsafe::{op}<' not in consumer:
            raise ValueError(f'Missing direct Unsafe {op} lowering')
    if consumer.count('invoke_runtime_api(&leanclr::intrinsics::convert_to_integer_native<') < 12:
        raise ValueError('Missing direct AOT conversion calls')

    build = build_root / 'build'
    config = ['-DLEANCLR_BCL_ADAPTER=CORECLR_NET10'] if CORE else []
    if CORE and args.full:
        config.append('-DLEANCLR_EXECUTION_PROFILE=FULL')
    # Consumer probes only exercise inline emission. Explicit CoreLib input also
    # instantiates standalone wrappers, including icalls excluded by managed rules.
    if os.name == 'nt':
        library = 'System.Private.CoreLib' if CORE else 'mscorlib'
        wrappers = output / 'corelib'
        rules = output / 'corelib.xml'
        rules.write_text(f'<aot><assembly fullname="{library}" aot="0">'
                         '<type fullname="System.Version" aot="0"><method name="get_Major" aot="1"/>'
                         '</type></assembly></aot>')
        run('dotnet', 'out/dotnet/LeanAOT/Release/net8.0/LeanAOT.dll', *profile,
            '-d', runtime, '-a', library, '-o', wrappers, '--leanaot-aot-rule-file', rules)
        body = '\n'.join(p.read_text(encoding='utf-8-sig') for p in wrappers.glob('*.method_body_part*.cpp'))
        required = ['System.Version::get_Major()']
        if CORE:
            required += ['SystemException::is_immutable_agile_exception', 'SystemException::prepare_for_foreign_exception_raise',
                         'SystemGC::collection_count', 'SystemString::fast_allocate_string_native',
                         'SystemRuntimeFieldHandle::get_static_field_handle<', 'metadata_import_get_default_value']
            required.append('SystemThreadingThread::yield_internal')
            for imported in ('System.Reflection.RuntimeAssembly::GetManifestResourceNames(System.Runtime.CompilerServices.QCallAssembly,',
                             'System.Reflection.MethodBase::GetCurrentMethod(System.Runtime.CompilerServices.StackCrawlMarkHandle)'):
                if imported in body:
                    raise ValueError(f'Invoker-only QCall was emitted as a native wrapper: {imported}')
        else:
            required += ['SystemRuntimeType::get_nested_types_native', 'SystemReflectionRuntimeAssembly::get_aot_id_internal',
                         'SystemAppDomain::execute_assembly', 'SystemArgIterator::setup', 'Interop::kernel32_set_thread_error_mode']
        for name in required:
            if name not in body:
                raise ValueError(f'Missing CoreLib wrapper: {name}')
        config.append(f'-DCORELIB_WRAPPERS={wrappers.as_posix()}')
    run('cmake', '-S', 'src/tests/direct-calls', '-B', build, '-DCMAKE_BUILD_TYPE=Release',
        f'-DPROBES={generated.as_posix()}', *config)
    run('cmake', '--build', build, '--config', 'Release', '--target', 'direct-calls', 'direct-interp', '--parallel', '4')
    if os.name == 'nt':
        run(build / 'Release/corelib-wrappers.exe')
    for target in ('direct-interp', 'direct-calls'):
        runner = build / ('Release/' + target + '.exe' if os.name == 'nt' else target)
        for entry in ['TestInitializer', 'TestSignedDivision', 'TestCryptoBounds', 'TestAes', 'TestHashes', 'TestRandom',
                      'TestClock', 'TestDelegateIdentity', 'TestUnsafe', 'TestReflection', 'TestVectors',
                      'TestMath', 'TestReverse', 'TestTrace', 'TestAttributes', 'TestConversions', 'TestArrays']:
            print(target, entry, flush=True)
            subprocess.run([runner, '-l', output, '-l', runtime, '-e', 'Consumer::' + entry, 'Consumer'],
                           cwd=ROOT, check=True, timeout=30)
        # Check diagnostic behavior in a fresh process, independent of host flags.
        command = [runner, '-l', output, '-l', runtime, '-e', 'Consumer::TestTrace', 'Consumer']
        for enabled in (False, True):
            env = os.environ.copy()
            for flag in ('LEANCLR_REFLECTION_TRACE', 'LEANCLR_DYNAMIC_TRACE'):
                env.pop(flag, None)
                if enabled:
                    env[flag] = '1'
            result = subprocess.run(command, cwd=ROOT, check=True, timeout=30, env=env, stderr=subprocess.PIPE)
            if (b'leanclr-type-equals:' in result.stderr) != enabled:
                raise ValueError(f'{target}: incorrect reflection trace state')
            if target == 'direct-interp' and (b'leanclr-delegate:' in result.stderr) != enabled:
                raise ValueError(f'{target}: incorrect delegate trace state')
    workspace.cleanup()
