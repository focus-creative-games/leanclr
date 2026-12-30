"""Preprocess the production calli gate with the actual target macros (no SDK headers needed)."""
import argparse
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument('--clang', default='clang')
args = parser.parse_args()
runtime = Path(__file__).resolve().parents[2] / 'runtime'
cases = {
    'x86_64-pc-windows-msvc': 1,
    'aarch64-linux-android24': 1,
    'x86_64-linux-android24': 1,
    'armv7a-linux-androideabi24': 0,
    'i686-linux-android24': 0,
    'arm64-apple-ios17.0': 1,
    'arm64-apple-ios17.0-simulator': 1,
    'arm64-apple-macos14': 1,
    'arm64_32-apple-watchos8': 0,
    'x86_64-apple-macos14': 0,
    'wasm32-unknown-emscripten': 1,
    'aarch64-unknown-linux-gnu': 0,
}
for target, expected in cases.items():
    src = f'#include "vm/calli_abi.h"\n#if LEANCLR_HAS_NATIVE_CALLI != {expected}\n#error unexpected native calli availability\n#endif\n'
    subprocess.run([args.clang, '--target=' + target, '-ffreestanding', '-E', '-x', 'c++', '-I', runtime, '-'],
                   input=src, text=True, stdout=subprocess.DEVNULL, check=True)
print(f'Checked {len(cases)} native calli targets (minimal profile)')
