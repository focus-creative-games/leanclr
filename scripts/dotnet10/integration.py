"""Run the minimal .NET 10 interpreter/ABI/GC gate on the current native host."""
import argparse
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]


def installed_runtime():
    candidates = []
    for line in subprocess.check_output(['dotnet', '--list-runtimes'], text=True).splitlines():
        match = re.fullmatch(r'Microsoft\.NETCore\.App (10\.\d+\.\d+) \[(.+)\]', line)
        if match:
            candidates.append((tuple(map(int, match[1].split('.'))), Path(match[2]) / match[1]))
    if not candidates: raise RuntimeError('A .NET 10 runtime is required; pass --runtime')
    return max(candidates)[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime', type=Path)
    parser.add_argument('--configuration', choices=['Debug', 'Release', 'RelWithDebInfo'], default='Release')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--sanitizers', default='')
    parser.add_argument('--reference-version', help='Use this Microsoft.NETCore.App version for stock-runtime checks')
    parser.add_argument('--execution-profile', choices=['MINIMAL', 'FULL'], default='MINIMAL')
    args = parser.parse_args()
    runtime = (args.runtime or installed_runtime()).resolve()
    default_output = 'out/net10-full-f0/full-interp' if args.execution_profile == 'FULL' else 'out/net10-portable-gate'
    output = (args.output or ROOT / default_output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    environment = dict(os.environ)
    if args.sanitizers:
        if os.name == 'nt': parser.error('Use the MSVC ASan gate on Windows')
        environment.update(ASAN_OPTIONS='detect_leaks=0:halt_on_error=1:allocator_may_return_null=1',
                           UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
    def run(command, label, timeout=None):
        if label.endswith('-FullTls'):
            command = [sys.executable, ROOT / 'scripts/dotnet10/tls-fixture.py', *command]
            timeout = 45
        print('Running', label, flush=True)
        path = output / (label + '.log')
        with path.open('w', encoding='utf-8') as stream:
            process = subprocess.run(list(map(str, command)), cwd=ROOT, stdout=stream,
                                     stderr=subprocess.STDOUT, timeout=timeout, env=environment)
        if process.returncode:
            details = path.read_text(encoding="utf-8", errors="replace")[-4000:]
            if os.environ.get('GITHUB_ACTIONS') == 'true':
                annotation = details.replace('%', '%25').replace('\r', '%0D').replace('\n', '%0A')
                print(f'::error title={path.name}::{annotation}', flush=True)
            raise RuntimeError(f'{path}: {process.returncode}\n{details}')
    native = output / 'native'
    contracts = output / 'contracts'
    for source, build, label in [('src/tools/leanrun', native, 'runner'), ('src/tests/net10-contracts', contracts, 'contracts')]:
        command = ['cmake', '-S', ROOT / source, '-B', build, '-DLEANCLR_BCL_ADAPTER=CORECLR_NET10',
                   f'-DCMAKE_BUILD_TYPE={args.configuration}', f'-DLEANCLR_NET10_RUNTIME_DIR={runtime.as_posix()}',
                   f'-DLEANCLR_EXECUTION_PROFILE={args.execution_profile}']
        if os.name == 'nt': command += ['-A', 'x64']
        if args.sanitizers: command += [f'-DLEANCLR_SANITIZERS={args.sanitizers}']
        run(command, label + '-configure')
        run(['cmake', '--build', build, '--config', args.configuration, '--parallel', '4'], label + '-build')
    run(['ctest', '--test-dir', contracts, '-C', args.configuration, '--output-on-failure'], 'native-contracts', 120)
    suffix = '.exe' if os.name == 'nt' else ''
    runner = native / ('bin/' + (args.configuration + '/' if os.name == 'nt' else '') + 'leanrun' + suffix)
    managed_configuration = 'Debug' if args.configuration == 'Debug' else 'Release'
    results = []
    for assembly in ['ManagedNet10.Smoke', 'ManagedNet10.GcContracts', 'ManagedNet10.ApiContracts']:
        project = ROOT / f'src/tests/managed-net10/{assembly}/{assembly}.csproj'
        run(['dotnet', 'build', project, '-c', managed_configuration], assembly + '-build')
        directory = ROOT / f'out/dotnet/{assembly}/{managed_configuration}/net10.0'
        visibility = 'private' if assembly == 'ManagedNet10.Smoke' else 'public'
        source_text = project.with_name('Program.cs').read_text(encoding='utf-8-sig')
        entries = re.findall(rf'{visibility} static void (Test\w+)\(\)', source_text)
        if assembly == 'ManagedNet10.ApiContracts' and args.execution_profile == 'FULL':
            entries.remove('TestWorkerThreadRejected')
            full_entries = re.findall(r'public static void (Full\w+)\(\)', source_text)
            entries.extend(full_entries)
        for entry in entries:
            stats = ['--execution-stats'] if entry in ('FullParallelArrays', 'FullParallelGraphs') else []
            run([runner, *stats, '-l', directory, '-l', runtime, '-e', f'{assembly}.Program::{entry}', assembly], assembly + '-' + entry, 30)
            if stats and not re.search(r'overlapping_array_claims=[1-9]', (output / f'{assembly}-{entry}.log').read_text()):
                raise RuntimeError('The managed array workers did not overlap in the interpreter')
            results.append(dict(assembly=assembly, entry=entry, passed=True))
        if assembly == 'ManagedNet10.ApiContracts' and args.execution_profile == 'FULL':
            version = ['--fx-version', args.reference_version] if args.reference_version else []
            run([sys.executable, ROOT / 'scripts/dotnet10/check-failed-shutdown.py', runner, '-l', directory, '-l', runtime,
                 '-e', f'{assembly}.Program::FailWithBackgroundWorkers', assembly], 'failed-shutdown', 45)
            if sys.platform.startswith('linux'):
                from datetime import datetime, timezone
                from zoneinfo import ZoneInfo
                year = datetime.now(timezone.utc).year
                for zone in ('UTC', 'America/New_York', 'Australia/Sydney', 'Asia/Kathmandu'):
                    offsets = [datetime(year, m, 15, 12, tzinfo=timezone.utc).astimezone(ZoneInfo(zone)).utcoffset()
                               for m in range(1, 13)]
                    run(['env', 'TZ=' + zone, 'LEANCLR_ZONE_OFFSETS=' + ','.join(str(int(t.total_seconds() // 60)) for t in offsets),
                         runner, '-l', directory, '-l', runtime, '-e', f'{assembly}.Program::CheckLocalTimeZone',
                         assembly], 'zone-' + zone.replace('/', '-'), 30)
            run([sys.executable, ROOT / 'scripts/dotnet10/resource-trend.py', '--output', output / 'resource-trend.json',
                 '--', runner, '-l', directory, '-l', runtime, '-e', f'{assembly}.Program::MeasureResourceTrend',
                 assembly], 'resource-trend', 120)
            for entry in full_entries:
                run(['dotnet', *version, directory / (assembly + '.dll'), entry], 'stock-runtime-' + entry, 30)
        if assembly == 'ManagedNet10.GcContracts':
            version = ['--fx-version', args.reference_version] if args.reference_version else []
            run(['dotnet', *version, directory / (assembly + '.dll')], 'stock-runtime-gc', 120)
    run(['python', ROOT / 'scripts/dotnet10/check-layout-rejection.py', '--runner', runner,
         '--runtime-dir', runtime, '--assembly-dir', ROOT / f'out/dotnet/ManagedNet10.Smoke/{managed_configuration}/net10.0',
         '--output', output / 'incompatible-corelib'], 'layout-rejection', 60)
    (output / 'results.json').write_text(json.dumps(dict(host=platform.platform(), architecture=platform.machine(),
        execution_profile=args.execution_profile, sanitizers=args.sanitizers, tests=results), indent=2) + '\n', encoding='utf-8')
    print(f'{len(results)} managed entries, native contracts and CoreLib rejection passed')


if __name__ == '__main__':
    main()
