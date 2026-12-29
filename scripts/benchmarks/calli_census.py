"""Win64 LeanAOT generation time and peak working set. Run verify-native.ps1 first."""
import argparse
import ctypes
import json
import os
from pathlib import Path
import statistics
import subprocess
import time

from profile_array_allocator import ProcessMemoryCounters

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'out/calli-census'
TOOL = Path('out/dotnet/LeanAOT/Release/net8.0/LeanAOT.dll')
CORE = (ROOT / 'src/runtime/bcl/coreclr-net10/pinvokes/coreclr_qcall.cpp').exists()
BCL = (Path(os.environ.get('LEANCLR_NET10_RUNTIME_DIR', ROOT / 'out/net10-runtime-win-x64/runtimes/win-x64/lib/net10.0'))
       if CORE else ROOT / 'src/libraries/mono-4.5')
LIB = 'System.Private.CoreLib' if CORE else 'mscorlib'
PROFILE = 'coreclr-net10' if CORE else 'mono-4.5'
RULES = """<aot>
  <assembly fullname="*" aot="0" />
  <assembly fullname="AotBaseline" aot="1" />
  <assembly fullname="{lib}" aot="0">
    <type fullname="System.Version" aot="0">
      <method name="get_Major" aot="1" />
      <method name="get_Minor" aot="1" />
    </type>
    <type fullname="System.ReadOnlySpan`1" aot="0">
      <method name="get_Item" aot="1" />
      <method name="get_Length" aot="1" />
      <method name="Slice" aot="1" />
    </type>
    <type fullname="System.Span`1" aot="0">
      <method name="get_Item" aot="1" />
      <method name="get_Length" aot="1" />
      <method name="Slice" aot="1" />
    </type>
  </assembly>
</aot>"""


def measure(command, log):
    get_info = ctypes.windll.kernel32.K32GetProcessMemoryInfo
    get_info.argtypes = [ctypes.c_void_p, ctypes.POINTER(ProcessMemoryCounters), ctypes.c_ulong]
    counters = ProcessMemoryCounters()
    counters.cb = ctypes.sizeof(counters)
    with log.open('wb') as stream:
        start = time.perf_counter()
        with subprocess.Popen(command, stdout=stream, stderr=subprocess.STDOUT) as proc:
            try:
                status = proc.wait(timeout=60)
            except subprocess.TimeoutExpired:
                proc.kill()
                raise
            elapsed = time.perf_counter() - start
            if not get_info(int(proc._handle), ctypes.byref(counters), counters.cb) or not counters.PeakWorkingSetSize:
                raise ctypes.WinError()
    return dict(exit=status, seconds=elapsed, peak_mib=counters.PeakWorkingSetSize / 2**20)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--baseline', type=Path, default=OUT / 'baseline' / TOOL)
    ap.add_argument('--runs', type=int, default=5)
    opts = ap.parse_args()
    if opts.runs < 1:
        ap.error('runs must be positive')
    OUT.mkdir(parents=True, exist_ok=True)
    rules = OUT / 'bench.xml'
    rules.write_text(RULES.format(lib=LIB))
    sdk = next(s for s in reversed(subprocess.check_output(['dotnet', '--list-sdks'], text=True).splitlines())
               if s.startswith('10.'))
    version, home = sdk.split(' [')
    csc = Path(home.rstrip(']')) / version / 'Roslyn/bincore/csc.dll'
    managed = OUT / 'managed'
    managed.mkdir(exist_ok=True)
    subprocess.run(['dotnet', csc, '/nologo', '/noconfig', '/optimize+', '/nostdlib+', '/target:library',
                    '/r:' + str(BCL / (LIB + '.dll')), '/out:' + str(managed / 'AotBaseline.dll'),
                    ROOT / 'src/benchmarks/il-families/SpanCases.cs'], check=True)
    fixtures = ROOT / 'out/calli/verification' / ('net10' if CORE else 'mono')
    cases = {
        'core': ['-d', managed, '-a', 'AotBaseline', '-a', LIB, '--leanaot-aot-rule-file', rules],
        'mixed': ['-d', fixtures, '-a', 'CalliTests', '-a', 'CalliILTests'],
    }
    versions = [('before', opts.baseline), ('after', ROOT / TOOL)]
    rows = []
    for case, args in cases.items():
        expected = None
        for i in range(opts.runs + 1):
            for name, tool in versions[::1 if i % 2 == 0 else -1]:
                dest = OUT / (case + '-' + name)
                log = OUT / f'{case}-{name}-{i}.log'
                row = measure(['dotnet', tool, '--leanaot-runtime-api-profile', PROFILE, '-d', BCL,
                               *args, '-o', dest], log)
                if row['exit']:
                    if not (case == 'core' and name == 'before' and CORE and
                            b'Native calli signature census exceeded' in log.read_bytes()):
                        raise RuntimeError(log)
                else:
                    inventory = json.loads((dest / 'calli_bridges.json').read_text())
                    keys = sorted({s['signature'] for s in inventory['sites'] if s['status'] == 'generated'})
                    if len(keys) != inventory['bridge_count'] or (expected is not None and keys != expected):
                        raise RuntimeError('Inconsistent bridge set: ' + str(log))
                    expected = keys
                    if case == 'core':
                        bodies = dest.glob(LIB.replace('.', '_') + '.method_body*.cpp')
                        body = ''.join(p.read_text(encoding='utf-8') for p in bodies)
                        if not all('Method: System.Int32 System.Version::get_' + v in body for v in ('Major', 'Minor')):
                            raise RuntimeError('Missing CoreLib AOT bodies')
                        if name == 'after' and inventory['generic_instances'] != 0:
                            raise RuntimeError('Unexpected generic expansion')
                        if name == 'after' and CORE and not keys:
                            raise RuntimeError('Missing CoreLib native bridges')
                    elif not {'1:9(9,9)', '1:11(11,11)'}.issubset(keys):
                        raise RuntimeError('Missing closed generic bridges')
                if i:
                    rows.append(dict(case=case, version=name, run=i, **row))
                    (OUT / 'measurements.json').write_text(json.dumps(rows, indent=2))
        for name, _ in versions:
            samples = [r for r in rows if r['case'] == case and r['version'] == name]
            print(case, name, sum(r['exit'] == 0 for r in samples), 'completed',
                  *(round(statistics.median(r[k] for r in samples), 3) for k in ('seconds', 'peak_mib')), flush=True)


if __name__ == '__main__':
    main()
