"""Fetch a pinned Windows-flavor CoreLib of the target pointer width for minimal gates."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--version', default='10.0.8')
parser.add_argument('--rid', choices=['win-x86', 'win-x64'], default='win-x86')
parser.add_argument('--output', type=Path)
parser.add_argument('--verify-pinned', action='store_true', help='Check the F0 package and CoreLib SHA-256 hashes')
args = parser.parse_args()
if not re.fullmatch(r'10\.\d+\.\d+', args.version): parser.error('A stable .NET 10 patch version is required')
output = (args.output or ROOT / f'out/net10-runtime-{args.rid}').resolve()
if not output.is_relative_to(ROOT / 'out'): parser.error('Output must stay under repository out/')
output.mkdir(parents=True, exist_ok=True)
package = f'microsoft.netcore.app.runtime.{args.rid}.{args.version}.nupkg'
archive = output / package
url = f'https://api.nuget.org/v3-flatcontainer/microsoft.netcore.app.runtime.{args.rid}/{args.version}/{package}'
pinned = {
    ('10.0.8', 'win-x64'): ('bacac504b1398a5e60b64204e32143c1d2f0ca56fb1127d8157e4d20ac880411',
                           '5b6700e2802afdb2cc4863b096760a66442e89fd6ee5edb718c697ae5cf33ddc'),
    ('10.0.8', 'win-x86'): ('895042be95b1339c74885892b89db1b9c5f38c18b0b7bfd755fe1f3961ac5221',
                           'e0457d3ebff7ad8f87534d0163786c66f623b7118f2e82f22fa0e8b6d8f61a28'),
}
if args.verify_pinned and (args.version, args.rid) not in pinned:
    parser.error('No pinned hashes for this runtime version and RID')
expected = pinned.get((args.version, args.rid)) if args.verify_pinned else None
if not archive.exists():
    partial = archive.with_suffix('.partial')
    with urllib.request.urlopen(url, timeout=60) as source, partial.open('wb') as target:
        import shutil
        shutil.copyfileobj(source, target)
    partial.replace(archive)
package_hash = hashlib.sha256(archive.read_bytes()).hexdigest()
if expected and package_hash != expected[0]:
    raise RuntimeError(f'Package SHA-256 mismatch: {archive}')
with zipfile.ZipFile(archive) as package_zip:
    for entry in package_zip.infolist():
        if not entry.filename.startswith(f'runtimes/{args.rid}/lib/net10.0/') or entry.is_dir(): continue
        target = (output / entry.filename).resolve()
        if not target.is_relative_to(output): raise RuntimeError('Unsafe package entry')
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(package_zip.read(entry))
runtime = output / f'runtimes/{args.rid}/lib/net10.0'
corelib = runtime / 'System.Private.CoreLib.dll'
corelib_hash = hashlib.sha256(corelib.read_bytes()).hexdigest()
if expected and corelib_hash != expected[1]:
    raise RuntimeError(f'CoreLib SHA-256 mismatch: {corelib}')
(output / 'provenance.json').write_text(json.dumps(dict(url=url, package_sha256=package_hash,
    corelib_sha256=corelib_hash), indent=2) + '\n', encoding='utf-8')
print(runtime)
