"""Measure fixed total work over 1, 2 and 4 managed workers."""
import argparse
import json
import os
from pathlib import Path
import random
import re
import statistics
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "fixture", "interpreter", "aot", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--f0-interpreter", type=Path)
    parser.add_argument("--samples", type=int, default=7)
    args = parser.parse_args()
    prefix = ["-l", str(args.fixture.parent), "-l", str(args.runtime), "-e", "ManagedNet10.ApiContracts.Program::MeasureWorkers", "ManagedNet10.ApiContracts"]
    programs = {"interpreter": [str(args.interpreter), "--execution-stats", *prefix], "aot": [str(args.aot), "--execution-stats", *prefix],
                "stock": ["dotnet", "--fx-version", "10.0.8", str(args.fixture), "MeasureWorkers"]}
    if args.f0_interpreter:
        programs["f0-interpreter"] = [str(args.f0_interpreter), *prefix]
    order = [(name, n, sample) for name in programs for n in ([1] if name.startswith("f0") else [1, 2, 4]) for sample in range(args.samples)]
    random.Random(20261212).shuffle(order)
    rows = []
    for name, workers, sample in order:
        out = subprocess.run(programs[name], env=dict(os.environ, LEANCLR_BENCH_WORKERS=str(workers)), capture_output=True, text=True, timeout=40)
        match = re.search(r"workers=(\d+) iterations=(\d+) ticks=(\d+)", out.stdout)
        if out.returncode or not match or int(match[1]) != workers:
            raise RuntimeError(f"{name}/{workers}: {out.stdout} {out.stderr}")
        overlaps = re.search(r"overlapping_array_claims=(\d+)", out.stdout + out.stderr)
        if name in ("interpreter", "aot") and workers > 1 and (not overlaps or int(overlaps[1]) < 1):
            raise RuntimeError("Multi-worker sample did not observe overlapping claims")
        rows.append(dict(engine=name, workers=workers, sample=sample, iterations=int(match[2]), ms=int(match[3]) / 10000,
                         overlaps=int(overlaps[1]) if overlaps else None))
    medians = {name: {str(n): statistics.median(r["ms"] for r in rows if r["engine"] == name and r["workers"] == n)
                      for n in sorted({r["workers"] for r in rows if r["engine"] == name})} for name in programs}
    args.output.write_text(json.dumps(dict(median_ms=medians, samples=rows), indent=2) + "\n")
    print(json.dumps(medians))


if __name__ == "__main__":
    main()
