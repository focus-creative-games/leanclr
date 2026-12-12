"""Compose the pinned CoreLib with the official Full-profile TLS assemblies for the host."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
CORELIB_SHA = "5b6700e2802afdb2cc4863b096760a66442e89fd6ee5edb718c697ae5cf33ddc"
PLATFORM_ASSEMBLIES = ("System.Net.Security.dll", "System.Security.Cryptography.dll")


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--corelib-dir", type=Path, required=True)
    parser.add_argument("--platform-dir", type=Path, help="Microsoft.NETCore.App/10.0.8 for the target Linux architecture")
    parser.add_argument("--output", type=Path, default=ROOT / "out/net10-full-linux-runtime")
    args = parser.parse_args()
    corelib = args.corelib_dir.resolve()
    if digest(corelib / "System.Private.CoreLib.dll") != CORELIB_SHA:
        parser.error("Expected the verified 10.0.8 win-x64 CoreLib package")
    if sys.platform == "win32" and not args.platform_dir:
        print(corelib)
        return
    platform = args.platform_dir
    if platform is None:
        runtimes = subprocess.check_output(["dotnet", "--list-runtimes"], text=True)
        matches = re.findall(r"^Microsoft\.NETCore\.App 10\.0\.8 \[(.+)\]$", runtimes, re.M)
        if not matches:
            parser.error("Install .NET 10.0.8 or supply --platform-dir")
        platform = Path(matches[0]) / "10.0.8"
    if platform.name != "10.0.8" or not (platform / "libSystem.Security.Cryptography.Native.OpenSsl.so").is_file():
        parser.error("Expected a Linux .NET 10.0.8 runtime including the OpenSSL provider")
    manifest = json.loads((platform / "Microsoft.NETCore.App.deps.json").read_text(encoding="utf-8-sig"))
    target = manifest["runtimeTarget"]["name"]
    rid = target.rsplit("/", 1)[-1]
    if rid not in ("linux-x64", "linux-arm64") or f"Microsoft.NETCore.App.Runtime.{rid}/10.0.8" not in manifest["targets"][target]:
        parser.error("Expected the .NET 10.0.8 Linux x64 or ARM64 runtime package")
    output = args.output.resolve()
    if not output.is_relative_to(ROOT / "out") or output == corelib or output == platform.resolve():
        parser.error("Use a distinct output directory below out/")
    for name in PLATFORM_ASSEMBLIES:
        if not (corelib / name).is_file() or not (platform / name).is_file():
            parser.error(f"Missing platform assembly {name}")
    output.mkdir(parents=True, exist_ok=True)
    hashes = {}
    for base in corelib.glob("*.dll"):
        source = platform / base.name if base.name in PLATFORM_ASSEMBLIES else base
        shutil.copyfile(source, output / base.name)
        if base.name in PLATFORM_ASSEMBLIES:
            hashes[base.name] = digest(source)
    (output / "provenance.json").write_text(json.dumps(dict(corelib_sha256=CORELIB_SHA, runtime_identifier=rid, linux_assembly_sha256=hashes), indent=2) + "\n")
    print(output)


if __name__ == "__main__":
    main()
