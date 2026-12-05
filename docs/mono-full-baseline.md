# Mono full baseline at 5e1a0403

Build LeanAOT Release and run scripts/test/mono-inventory.ps1 using PowerShell 7.
The recursive inventory includes facades. 287 files, 2092 internal calls and
2974 native import declarations. Hashes and signatures are in bcl.tsv.
The source inventories are candidates for manual review, not proof of coverage.

Windows x64 Release hotspot fixture, default protocol, five runs per backend
took 0.30 s combined including process startup. AOT 945664 bytes, interpreter
883712 bytes. This short correctness fixture cannot establish throughput.

| Area | Baseline risk | Target |
|---|---|---|
| vm/monitor, bcl/mono/rt_thread, icalls/system_threading_thread | simulated locking, start, sleep, join | M2 |
| interp/machine_state, interpreter, codegen/leanclr_common, vm/rt_exception | shared roots and stacks | M1 |
| metadata, vm/runtime, profile, mark_sweep | mutable caches, initialization and allocation | M2 |
| static fields, byref, bulk copies, native callbacks, atomic exchange | incomplete barrier coverage | M4 |
| Reflection.Emit, AppDomain, native TLS and globalization libraries | require behavioral and dependency audit | M3–M5 |

Windows x64 is the local test target. Linux x64 sanitizer and ARM64 device
validation are required before release. Browser builds need separate threaded
and single-thread profiles. No platform parity is inferred from registration.
