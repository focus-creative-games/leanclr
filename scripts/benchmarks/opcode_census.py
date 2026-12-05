"""Count static CIL and lowered interpreter instructions without invoking managed methods."""
import argparse
import csv
import hashlib
from pathlib import Path
import re
import subprocess
import xml.etree.ElementTree as ET
from collections import Counter

ROOT = Path(__file__).resolve().parents[2]
SPEC = ROOT / 'src/generator/ll-opcodes.xml'
DEFS = ROOT / 'src/runtime/interp/generated/ll_opcodes_defs.inc'
BCL = ROOT / 'src/libraries/mono-4.5'


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_csv(path, header, rows):
    with path.open('w', newline='', encoding='utf-8') as f:
        writer = csv.writer(f)
        writer.writerow(header)
        writer.writerows(rows)


def priorities(counts):
    """Keep tied counts together, including at cumulative coverage boundaries."""
    total = sum(counts.values())
    if not total:
        raise ValueError('No lowered instructions')
    seen = 0
    tiers = {}
    for count, multiplicity in sorted(Counter(counts.values()).items(), reverse=True):
        tiers[count] = next((tier for percent, tier in ((50, 0), (90, 100), (99, 1000))
                             if seen * 100 < total * percent), 10000)
        seen += count * multiplicity
    return {name: tiers[count] for name, count in counts.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('scanner', type=Path)
    parser.add_argument('assemblies', nargs='*', type=Path, help='Additional DLLs alongside bundled mscorlib')
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--apply', action='store_true', help='Update XML priorities; regenerate opcodes afterwards')
    args = parser.parse_args()
    dlls = [BCL / 'mscorlib.dll', *args.assemblies]
    names = [p.stem for p in dlls]
    if len(set(names)) != len(names):
        raise ValueError('Duplicate assembly')
    paths = list(dict.fromkeys([BCL, BCL / 'Facades', *(p.resolve().parent for p in dlls)]))
    ll = {int(code): name for name, code in re.findall(r'(\w+) = (\d+),', DEFS.read_text())}
    cil = {int(op.get('o2'), 16) + (256 if int(op.get('o1'), 16) == 254 else 0): op.get('name')
           for op in ET.parse(SPEC.with_name('cil-opcodes.xml')).findall('opcode')
           if int(op.get('o1'), 16) in (254, 255)}
    coverage, skipped, raw, lowered = [], [], [], []
    for dll in dlls:
        resolved = next(path / dll.name for path in paths if (path / dll.name).is_file())
        if not resolved.samefile(dll):
            raise ValueError(f'Shadowed assembly: {dll}')
        lines = subprocess.check_output([args.scanner.resolve(), dll.stem, *paths], text=True).splitlines()
        header, digest, methods = lines[0].split()
        if header != 'H' or digest != sha(DEFS):
            raise ValueError('Opcode definitions changed; rebuild opcode-census')
        c, l = Counter(), Counter()
        bodies = ok = covered = instructions = 0
        for line in lines[1:]:
            kind, index, count, *status = line.split()
            index, count = int(index), int(count)
            if kind == 'M':
                bodies += 1
                instructions += count
                if status == ['ok']:
                    covered += count
                    ok += 1
                else:
                    skipped.append((dll.stem, f'0x{0x06000000 | index:08X}', count, status[0]))
            elif kind == 'C':
                c[cil[index]] += count
            elif kind == 'L':
                l[ll[index]] = count
            else:
                raise ValueError(line)
        if sum(c.values()) != instructions or len(l) != len(ll) or not ok:
            raise ValueError(f'Incomplete census: {dll}')
        raw.append(c)
        lowered.append(l)
        coverage.append((dll.stem, sha(dll), methods, bodies, ok, instructions, covered, sum(l.values())))

    out = args.output
    out.mkdir(parents=True, exist_ok=True)
    write_csv(out / 'coverage.csv', ['assembly', 'sha256', 'methods', 'bodies', 'translated', 'cil', 'covered_cil', 'ir'], coverage)
    write_csv(out / 'skipped.csv', ['assembly', 'token', 'cil', 'reason'], skipped)
    total = {k: sum(c[k] for c in lowered) for k in ll.values()}
    tiers = priorities(total)
    write_csv(out / 'ir.csv', ['opcode', 'priority', 'total', *names],
              ([k, tiers[k], total[k], *(c[k] for c in lowered)] for k in sorted(total, key=lambda k: (-total[k], k))))
    write_csv(out / 'cil.csv', ['opcode', 'total', *names],
              ([k, sum(c[k] for c in raw), *(c[k] for c in raw)] for k in sorted(set().union(*raw))))
    if args.apply:
        def update(match):
            name = re.sub('_L$', 'Large', match[2])
            priority = tiers.pop(name)
            attr = '' if priority == 10000 else f' priority="{priority}"'
            return match[1] + attr + re.sub(r'\s+priority="[^"]*"', '', match[3])
        source = SPEC.read_text(encoding='utf-8')
        updated = re.sub(r'(<opcode name="([^"]+)")([^>]*>)', update, source)
        if tiers:
            raise ValueError(f'Unmatched opcodes: {list(tiers)}')
        if updated != source:
            SPEC.write_text(updated, encoding='utf-8')


if __name__ == '__main__':
    main()
