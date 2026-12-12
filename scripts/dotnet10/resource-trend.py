"""Sample OS resources and the post-GC managed heap within one long-lived runtime."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time


def resources(pid):
    if os.name == "nt":
        command = f"$p=Get-Process -Id {pid}; Write-Output ($p.Threads.Count.ToString()+' '+$p.HandleCount+' '+$p.WorkingSet64)"
        output = subprocess.check_output(["powershell.exe", "-NoProfile", "-Command", command], text=True)
        threads, handles, rss = map(int, output.split())
    else:
        proc = Path("/proc") / str(pid)
        threads = len(list((proc / "task").iterdir()))
        handles = len(list((proc / "fd").iterdir()))
        rss = int((proc / "statm").read_text().split()[1]) * os.sysconf("SC_PAGE_SIZE")
    return dict(threads=threads, handles=handles, rss_bytes=rss)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if not command:
        parser.error("Supply the runtime command after --")
    samples = []
    with tempfile.TemporaryDirectory(prefix="leanclr-resource-") as temp:
        path = Path(temp)
        with (path / "runner.log").open("w") as log:
            child = subprocess.Popen(command, env=dict(os.environ, LEANCLR_TREND_DIR=temp), stdout=log, stderr=subprocess.STDOUT)
            try:
                for i in range(12):
                    marker = path / f"round-{i}"
                    deadline = time.monotonic() + 30
                    while not marker.exists():
                        if child.poll() is not None or time.monotonic() > deadline:
                            raise RuntimeError(f"Resource round {i} stalled: " + (path / "runner.log").read_text(errors="replace")[-1500:])
                        time.sleep(0.01)
                    samples.append(dict(round=i, heap_bytes=int(marker.read_text()), **resources(child.pid)))
                    (path / f"ack-{i}").touch()
                if child.wait(timeout=15):
                    raise RuntimeError((path / "runner.log").read_text(errors="replace")[-1500:])
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait()
    measured = samples[3:]
    summary = {key: dict(first=measured[0][key], last=measured[-1][key], maximum=max(s[key] for s in measured),
                         minimum=min(s[key] for s in measured)) for key in ("threads", "handles", "heap_bytes", "rss_bytes")}
    args.output.write_text(json.dumps(dict(warmup_rounds=3, samples=samples, summary=summary), indent=2) + "\n")
    print(json.dumps(summary))


if __name__ == "__main__":
    main()
