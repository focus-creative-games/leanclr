"""Run continuous Mono full service and GC workload with process watchdogs."""
import argparse
import ctypes
import json
import os
from pathlib import Path
import re
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]
PATTERN = re.compile(
    r'^SOAK (\w+) elapsed ([\d.]+) cycles (\d+) heap (\d+) rss (\d+) fallbacks (\d+)$',
    re.M,
)


def start(build, managed, output, backend, mode, seconds):
    is_windows = os.name == 'nt'
    executable = build / ('Release' if is_windows else '.') / (backend + ('.exe' if is_windows else ''))
    log = output / f'{backend}-{mode}.log'
    env = {**os.environ, 'LEANCLR_SOAK_SECONDS': str(seconds), 'LEANCLR_SOAK_GC': mode,
           'LEANCLR_MONO_MACHINE_CONFIG': str(ROOT / 'src/tests/aot-hotspots/machine.config')}
    with log.open('wb') as stream:
        proc = subprocess.Popen([executable, managed], cwd=build, env=env, stdout=stream, stderr=subprocess.STDOUT)
    return (proc, log, backend, mode)


def validate(run, seconds):
    proc, log, backend, mode = run
    data = log.read_text(encoding='utf8', errors='replace')
    rows = [row for row in PATTERN.findall(data) if row[0] == mode]
    if proc.returncode != 0 or not rows or float(rows[-1][1]) < seconds:
        raise RuntimeError(f'{log} exit {proc.returncode}\n{data[-5000:]}')
    return dict(backend=backend, mode=mode, elapsed=float(rows[-1][1]), cycles=int(rows[-1][2]),
                max_managed=max(int(row[3]) for row in rows), max_rss=max(int(row[4]) for row in rows),
                last_managed=int(rows[-1][3]), last_rss=int(rows[-1][4]), fallbacks=int(rows[-1][5]))


def handle_count(pid):
    if os.name == 'nt':
        from ctypes import wintypes
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel.OpenProcess.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        kernel.GetProcessHandleCount.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
        handle = kernel.OpenProcess(0x1000, False, pid)
        if handle:
            try:
                count = wintypes.DWORD()
                if kernel.GetProcessHandleCount(handle, ctypes.byref(count)):
                    return count.value
            finally:
                kernel.CloseHandle(handle)
        return None
    try:
        return len(os.listdir(f'/proc/{pid}/fd'))
    except OSError:
        return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, default=ROOT / 'out/aot-hotspots/build')
    parser.add_argument('--managed', type=Path, default=ROOT / 'out/aot-hotspots/managed')
    parser.add_argument('--output', type=Path, default=ROOT / 'out/mono-soak')
    parser.add_argument('--seconds', type=int, required=True)
    args = parser.parse_args()
    if not 1 <= args.seconds <= 7 * 86400:
        parser.error('--seconds must be within one second and seven days')
    args.output.mkdir(parents=True, exist_ok=True)
    report = args.output / 'result.json'
    if report.exists():
        parser.error(f'{report} already exists, choose a fresh output directory')
    sha = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    runs, results = [], []
    try:
        for backend in ('hotspot-aot', 'hotspot-interp'):
            for mode in ('full', 'incremental'):
                runs.append(start(args.build.resolve(), args.managed.resolve(), args.output, backend, mode, args.seconds))
        active = {run[0].pid: (run, time.monotonic(), 0) for run in runs}
        started = time.monotonic()
        deadline = started + args.seconds + 120
        handle_samples = {pid: [] for pid in active}
        next_sample = started
        while active:
            now = time.monotonic()
            if now >= next_sample:
                for pid in active:
                    count = handle_count(pid)
                    if count is not None:
                        handle_samples[pid].append(count)
                next_sample = now + 10
            for pid, (run, progress, bytes_seen) in list(active.items()):
                proc, log, _, _ = run
                if proc.poll() is not None:
                    result = validate(run, args.seconds)
                    samples = handle_samples[pid]
                    if samples:
                        warm_max = max(samples[:4])
                        result.update(handle_samples=len(samples), warm_handles=warm_max,
                                      max_handles=max(samples), last_handles=samples[-1])
                        if max(samples) > warm_max + 64:
                            raise RuntimeError(f'{log}: OS handle count grew from {warm_max} to {max(samples)}')
                    print(json.dumps(result), flush=True)
                    results.append(result)
                    del active[pid]
                    continue
                size = log.stat().st_size
                if size != bytes_seen:
                    active[pid] = (run, now, size)
                elif now - progress > 90 or now > deadline:
                    raise TimeoutError(f'{log}: soak stopped reporting progress')
            if active:
                time.sleep(1)
        report.write_text(json.dumps(dict(commit=sha, seconds=args.seconds, results=results), indent=2) + '\n', encoding='utf8')
    finally:
        for proc, _, _, _ in runs:
            if proc.poll() is None:
                proc.kill()
                proc.wait()


if __name__ == '__main__':
    main()
