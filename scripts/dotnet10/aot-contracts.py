"""Generate, compile and execute .NET 10 AOT smoke, real-heap GC and API contracts."""
import argparse
import hashlib
import platform
import json
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]


def checked(command, log, timeout=None):
    if log.stem.endswith('-FullTls'):
        command = [sys.executable, ROOT / 'scripts/dotnet10/tls-fixture.py', *command]
        timeout = 45
    print('Running', log.name, flush=True)
    with log.open('w', encoding='utf-8') as stream:
        process = subprocess.run(list(map(str, command)), cwd=ROOT, stdout=stream, stderr=subprocess.STDOUT, timeout=timeout)
    if process.returncode:
        details = log.read_text(encoding="utf-8", errors="replace")[-4000:]
        if os.environ.get('GITHUB_ACTIONS') == 'true':
            annotation = details.replace('%', '%25').replace('\r', '%0D').replace('\n', '%0A')
            print(f'::error title={log.name}::{annotation}', flush=True)
        raise RuntimeError(f'{log}: {process.returncode}\n{details}')


DIRECT_ENTRIES = ('TestNumericsIntrinsics', 'TestInterlockedIntrinsics')


def check_direct_intrinsics(generated):
    expected = {
        'TestNumericsIntrinsics': [
            f'{function}<{scalar}' for scalar in ('float', 'double')
            for function in ('intrinsics::fused_multiply_add', 'icalls::fused_multiply_add',
                             'icalls::log2', 'intrinsics::reciprocal', 'intrinsics::reciprocal_sqrt',
                             'icalls::sin_cos_pair')],
        'TestInterlockedIntrinsics': [
            'intrinsics::SystemThreadingInterlocked::memory_barrier',
            'intrinsics::SystemThreadingInterlocked::memory_barrier',
            'intrinsics::interlocked_add<int32_t>', 'intrinsics::interlocked_add<int64_t>',
            *[f'intrinsics::{op}<{scalar}>' for scalar in ('uint8_t', 'uint16_t')
              for op in ('exchange_narrow', 'compare_exchange_narrow', 'compare_exchange_narrow')]],
    }
    for path in generated.glob('ManagedNet10_Smoke.method_body_part*.cpp'):
        source = path.read_text(encoding='utf-8')
        for entry in DIRECT_ENTRIES:
            marker = f'// Method: System.Void ManagedNet10.Smoke.Program::{entry}()'
            if marker not in source:
                continue
            body = source.split(marker, 1)[1].split('\n}', 1)[0]
            calls = expected.pop(entry)
            for function in set(calls):
                if body.count('invoke_runtime_api(&leanclr::' + function) < calls.count(function):
                    raise RuntimeError(f'{entry} missing direct AOT call to {function}')
    if expected:
        raise RuntimeError(f'Missing AOT bodies for {list(expected)}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--target', choices=['native', 'wasm'], default='native')
    parser.add_argument('--emsdk', type=Path)
    parser.add_argument('--runtime', type=Path, required=True)
    parser.add_argument('--variant', choices=['default', 'optimized'], default='default')
    parser.add_argument('--configuration', choices=['Debug', 'Release', 'RelWithDebInfo'], default='Release')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--sanitizers', default='', help='Native Clang/GCC sanitizer list')
    parser.add_argument('--asan', action='store_true', help='MSVC AddressSanitizer; put its runtime DLL directory on PATH')
    parser.add_argument('--execution-profile', choices=['MINIMAL', 'FULL'], default='MINIMAL')
    args = parser.parse_args()
    if args.target == 'wasm' and args.execution_profile == 'FULL':
        parser.error('The FULL profile requires a native target')
    if args.target == 'wasm' and (not args.emsdk or args.asan or args.sanitizers):
        parser.error('Wasm requires --emsdk and does not use native sanitizer options')
    default_output = 'out/net10-full-f0/full-aot' if args.execution_profile == 'FULL' else 'out/net10-aot-current'
    output = (args.output or ROOT / default_output).resolve()
    if not output.is_relative_to(ROOT / 'out'):
        parser.error('--output must stay inside the repository out directory')
    if args.variant != 'default': output /= args.variant
    if args.target == 'wasm': output /= 'wasm'
    output.mkdir(parents=True, exist_ok=True)
    managed_configuration = 'Debug' if args.configuration == 'Debug' else 'Release'
    assemblies = ['ManagedNet10.Smoke', 'ManagedNet10.GcContracts', 'ManagedNet10.ApiContracts']
    checked(['dotnet', 'build', ROOT / 'src/leanaot/LeanAOT/LeanAOT.csproj', '-c', 'Release'], output / 'tool.log')
    directories = []
    for assembly in assemblies:
        checked(['dotnet', 'build', ROOT / f'src/tests/managed-net10/{assembly}/{assembly}.csproj', '-c', managed_configuration], output / (assembly + '-build.log'))
        directories.append(ROOT / f'out/dotnet/{assembly}/{managed_configuration}/net10.0')
    command = ['dotnet', ROOT / 'out/dotnet/LeanAOT/Release/net8.0/LeanAOT.dll', '--leanaot-runtime-api-profile', 'coreclr-net10']
    for directory in [*directories, args.runtime.resolve()]: command += ['-d', directory]
    for assembly in assemblies: command += ['-a', assembly]
    generated = output / 'generated'
    command += ['-o', generated]
    if args.variant == 'optimized':
        command += ['--leanaot-lightweight-returns', '--leanaot-packed-int32-returns',
                    '--leanaot-status-out-returns', '--leanaot-share-reference-generics']
    checked(command, output / 'generate.log')
    check_direct_intrinsics(generated)
    manifest = json.loads((generated / 'generic-aot-report.json').read_text(encoding='utf-8'))
    assert any(item['Reason'] == 'runtime-native-binding' for item in manifest['fallbacks'])
    assert any(item['Reason'] == 'vararg-calling-convention' and 'VarargsTarget' in item['Target'] for item in manifest['method_fallbacks'])
    assert manifest['packed_int32_returns'] == (args.variant == 'optimized')
    if args.execution_profile == 'FULL' and managed_configuration == 'Release':
        bodies = [path.read_text(encoding='utf-8-sig') for path in generated.glob('ManagedNet10_ApiContracts.method_body_part*.cpp')]
        for method, marker in [('AddArray', 'ParallelHeapScope'), ('MarkChildren', 'execution.touch_receiver')]:
            pattern = rf'\b\w*Program_{method}_\w+\([^;{{}}]*\) noexcept\s*\{{(?:(?!^\}}).)*{re.escape(marker)}'
            if not any(re.search(pattern, body, re.S | re.M) for body in bodies):
                raise RuntimeError(f'LeanAOT did not emit {marker} for {method}')
    native = output / ('asan' if args.asan else 'native')
    configure = ['cmake', '-S', ROOT / 'src/tests/aot-tester', '-B', native, f'-DCMAKE_BUILD_TYPE={args.configuration}',
                 '-DLEANCLR_BCL_ADAPTER=CORECLR_NET10', f'-DLEANCLR_EXECUTION_PROFILE={args.execution_profile}',
                 f'-DAOT_GENERATED_CPP_DIR={generated.as_posix()}']
    if args.target == 'wasm':
        configure += ['-G', 'Ninja', '-DLEANCLR_HOST=PORTABLE', '-DCMAKE_CROSSCOMPILING_EMULATOR=node',
            f'-DCMAKE_TOOLCHAIN_FILE={(args.emsdk.resolve() / "upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake").as_posix()}']
    elif os.name == 'nt': configure += ['-A', 'x64']
    if args.sanitizers: configure += [f'-DLEANCLR_SANITIZERS={args.sanitizers}']
    if args.asan:
        configure += ['-DCMAKE_CXX_FLAGS=/fsanitize=address', '-DCMAKE_C_FLAGS=/fsanitize=address',
                      '-DCMAKE_EXE_LINKER_FLAGS=/INCREMENTAL:NO']
    checked(configure, output / 'configure.log')
    checked(['cmake', '--build', native, '--config', args.configuration, '--parallel', '4'], output / 'build.log')
    runner = native / (f'bin/{args.configuration}/aot-tester.exe' if os.name == 'nt' else 'bin/aot-tester')
    prefix = []
    runtime = args.runtime.resolve()
    if args.target == 'wasm':
        import shutil
        stage = output / 'bcl'
        stage.mkdir(exist_ok=True)
        for library in runtime.glob('*.dll'):
            shutil.copy2(library, stage)
        runtime = stage.relative_to(ROOT).as_posix()
        directories = [directory.relative_to(ROOT).as_posix() for directory in directories]
        runner = native / 'bin/aot-tester.js'
        prefix = ['node']
    results = []
    for assembly, directory in zip(assemblies, directories):
        source = ROOT / f'src/tests/managed-net10/{assembly}/Program.cs'
        visibility = 'private' if assembly == 'ManagedNet10.Smoke' else 'public'
        source_text = source.read_text(encoding='utf-8-sig')
        entries = re.findall(rf'{visibility} static void (Test\w+)\(\)', source_text)
        if assembly == 'ManagedNet10.ApiContracts' and args.execution_profile == 'FULL':
            checked([sys.executable, ROOT / 'scripts/dotnet10/check-failed-shutdown.py', *prefix, runner, '-l', directory,
                     '-l', runtime, '-e', f'{assembly}.Program::FailWithBackgroundWorkers', assembly], output / 'failed-shutdown.log', timeout=45)
            entries.remove('TestWorkerThreadRejected')
            full_entries = re.findall(r'public static void (Full\w+)\(\)', source_text)
            entries.extend(full_entries)
        for entry in entries:
            stats = ['--execution-stats'] if entry in ('FullParallelArrays', 'FullParallelGraphs') else []
            command = [*prefix, runner, *stats, '-l', directory, '-l', runtime, '-e', f'{assembly}.Program::{entry}', assembly]
            if assembly == 'ManagedNet10.Smoke' and entry in DIRECT_ENTRIES:
                command.insert(len(prefix) + 1, '--require-aot-entry')
            checked(command, output / f'{assembly}-{entry}.log', timeout=30)
            if stats and not re.search(r'overlapping_array_claims=[1-9]', (output / f'{assembly}-{entry}.log').read_text()):
                raise RuntimeError('The managed array workers did not overlap in the AOT runner')
            results.append(dict(assembly=assembly, entry=entry, result='passed'))
        if assembly == 'ManagedNet10.GcContracts' and args.execution_profile == 'FULL':
            entry = 'FullIncrementalMutation'
            for backend, flags in [('interpreter', ['--interpret-contract']), ('aot', [])]:
                checked([*prefix, runner, *flags, '-l', directory, '-l', runtime, '-e', f'{assembly}.Program::{entry}', assembly],
                        output / f'{assembly}-{entry}-{backend}.log', timeout=30)
                results.append(dict(assembly=assembly, entry=entry, backend=backend, result='passed'))
    (output / 'results.json').write_text(json.dumps(dict(variant=args.variant, configuration=args.configuration,
        target=args.target, execution_profile=args.execution_profile, host=platform.platform(), corelib_sha256=hashlib.sha256((args.runtime / 'System.Private.CoreLib.dll').read_bytes()).hexdigest(),
        tests=results, generic_body_count=manifest['generic_body_count'], root_policy=('call-and-loop-safepoints-and-stable-byrefs' if args.execution_profile == 'FULL' else 'call-safepoints-and-stable-byrefs')), indent=2) + '\n', encoding='utf-8')
    print(f'{len(results)} .NET 10 AOT/GC/API entries passed ({args.variant})', flush=True)


if __name__ == '__main__':
    main()
