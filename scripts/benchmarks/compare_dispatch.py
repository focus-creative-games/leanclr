"""Compare Win64 interpreter builds using the same IL and a .NET checksum oracle."""
import argparse
import csv
import ctypes
import hashlib
import json
from pathlib import Path
import random
import statistics
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('managed', type=Path)
    parser.add_argument('builds', type=Path, help='Directory containing named build subdirectories')
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    if not ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(-1), 4):
        raise OSError("Cannot pin benchmark to logical CPU 2")
    builds = ['clang-before', 'clang-sorted', 'clang', 'msvc-before', 'msvc-sorted', 'msvc']
    binaries = {k: args.builds / k / 'il-interp.exe' for k in [*builds, 'clang-table']}
    dll = args.managed / 'AotBaseline.dll'
    args.output.mkdir(parents=True, exist_ok=True)
    manifest = {k: dict(bytes=f.stat().st_size, sha256=hashlib.sha256(f.read_bytes()).hexdigest())
                for k, f in {**binaries, dll.name: dll}.items()}
    (args.output / 'artifacts.json').write_text(json.dumps(manifest, indent=2) + '\n')
    rows = []
    for i in range(26):
        n = 3000000 if i in (4, 11) else 250000 if i in (21, 22, 23) else 1000000
        rows.append(json.loads(subprocess.check_output(['dotnet', dll, str(i), str(n)])))
    rng = random.Random(20261205)
    samples = {}
    with (args.output / 'samples.csv').open('w', newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['round', 'build', 'workload', 'iterations', 'checksum', 'ns_per_op'])
        for round_id in range(1, 10):
            rng.shuffle(rows)
            for row in rows:
                w, n = row['workload'], row['iterations']
                order = builds + (['clang-table'] if w in ('Field', 'Float64') else [])
                rng.shuffle(order)
                for build in order:
                    v = json.loads(subprocess.check_output([binaries[build], args.managed, w, str(n), '19']))
                    if (v['checksum'] != row['checksum'] or v['entry'] != 'interpreter'
                            or not v['interpreted_ir'] or v['iterations'] != n or v['workload'] != w):
                        raise ValueError((build, row, v))
                    samples.setdefault((w, build), []).append(v['ns_per_op'])
                    writer.writerow([round_id, build, w, n, v['checksum'], v['ns_per_op']])
            print('Completed round', round_id, flush=True)
    with (args.output / 'summary.csv').open('w', newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['workload', *builds, 'clang-table'])
        for w in sorted({w for w, _ in samples}):
            writer.writerow([w, *(statistics.median(samples[w, b]) if (w, b) in samples else ''
                                  for b in binaries)])


if __name__ == '__main__':
    main()
