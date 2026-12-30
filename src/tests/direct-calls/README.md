# LeanAOT direct calls

Run `python scripts/test/direct-calls.py --inventory-only` to compare literal
registration names in C++ tables and registration calls with the active
profile's icall and intrinsic bindings. Computed names are outside this scan.
Use exact signatures for overloads. Keep only intentional exceptions in
`non-direct.json`, grouped by reason. Stale exceptions fail the check.

For a direct API, expose a typed native implementation in a header, reuse it
in the interpreter adapter and add its binding to the profile. Add the BCL
signature to `direct-tests.txt` to exercise the generated call site.

Run `python scripts/test/direct-calls.py` for Mono. For CoreCLR append
`--runtime <directory containing System.Private.CoreLib.dll>` and add
`--full` on coreclr-full. The fixture emits IL using the actual BCL signatures,
including private methods. The check verifies each generated C++ call target
and links against the runtime. Synthetic calls are never executed because
they can have host side effects. Use runtime tests for behavior.

For Unix-only Mono signatures use `unix-tests.txt` and run
`python scripts/test/direct-calls.py --mono-unix <Linux Mono BCL directory>`.

The same build runs the separate Consumer and Registration fixtures through
the interpreter and a required AOT entry. These exercise cross-assembly
module initialization without invoking any synthetic probe. The CrossCalls entry
runs with an interpreted Remote assembly. It checks repeated constrained
calls to a struct override, an explicit interface implementation and
Guid.GetHashCode. The caller must resolve foreign implementations from
its own type and declaration tokens.

The native calli fixture also checks a registered P/Invoke
and an unregistered import sharing one linked symbol. Registration wins
for direct, delegate and reflection calls. The other AOT import still
uses its generated wrapper.

On Windows the same command generates a separate, filtered CoreLib build.
It checks the expected icall bindings, compiles and links the generated
translation units with the runtime, and runs `corelib-wrappers.exe`.
The native tests in `icall-abi.cpp` check argument and result handling without
executing arbitrary generated probes. Use the normal dynamic P/Invoke settings
for this target. Forcing every system import to be internal conflicts with
Windows SDK and CRT declarations.

For unfiltered Win64 CoreLib generation, add `--whole-corelib` to the command
above. This omits the AOT rule file, compiles all generated C++ files and
links the ABI test. Default generic limits and runtime fallback policies
still apply. Use `--build-root <directory>` for a separate directory per
branch if the source drive is short on space. The compiler also uses the
`TEMP` and `TMP` directories. See the [Win64 results](../../../docs/performance/corelib-aot-win64.md).
