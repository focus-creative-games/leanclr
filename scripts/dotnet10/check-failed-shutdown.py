"""Verify that a failed managed entry returns through the normal host shutdown path."""
import subprocess
import sys

process = subprocess.run(sys.argv[1:], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=30)
sys.stdout.buffer.write(process.stdout)
if process.returncode not in (-1, 255, 0xffffffff) or b"intentional worker shutdown failure" not in process.stdout or b"run failed." not in process.stdout:
    raise SystemExit(f"Unexpected runtime shutdown after managed failure (exit {process.returncode})")
