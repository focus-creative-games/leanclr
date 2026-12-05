# Mono full execution and GC

## Host contract

Initialization attaches the owner and acquires execution. Every additional
native thread calls leanclr_attach_thread before using VM APIs, and
leanclr_detach_thread before exiting. The owner shuts down after workers
have joined and all other hosts have detached. Shutdown during active
managed frames or with outstanding workers is declined. Restart is unsupported.

Pair leanclr_leave_execution and leanclr_enter_execution around host waits,
including native joins, long I/O and idle event loops. A callback arriving
during a native wait re-enters before using the VM and leaves before
returning to that wait. Root objects across these transitions with
leanclr_retain_object and release each handle once. Raw pointers alone do
not keep objects alive. Native code outside execution cannot read or
modify the heap, exposed argument buffers or other published roots.

## Scheduling and compatibility

A FIFO execution lock serializes shared heap access, metadata, icalls and
initialization. Each thread has separate interpreter, exception, native
argument and AOT root chains. Contended polls yield periodically on backward
branches and at AOT call sites. Blocking monitors, unnamed event waits,
sleep and join release execution. Arbitrary foreign calls require host
cooperation. There is no hard upper bound on time to reach a safe point.

Only eligible static integer loops without shared memory, calls or EH
release execution for parallel computation. The interpreter uses private
scratch space and leaves its published frame unchanged. Instrumented
methods use the synchronized path. General shared-heap parallelism remains
open. Managed priority is recorded without changing OS scheduling.
Thread interruption, abort, named events, mutex/semaphore waits, thread
pools and incremental GC are outside the validated subset.

Regenerate AOT with the mono-full tool. Execution protocol v1 uses bit 8
of the module protocol word. Its low three bits retain the return ABI.
Registration rejects older modules. Host icalls need a matching typed
lite entry for direct AOT and an invoker for interpreted calls.

## Verification

Run scripts/test/aot-hotspots.py with --all-protocols and separately
--gc-debug. Run scripts/test/aot-features.py for generics and EH.
Use LEANCLR_THREAD_BENCH=1 with verbose CTest for timing.
For Wasm threads, configure src/tests/aot-hotspots with the Emscripten
toolchain and the same generated source and managed fixture paths.
Use -pthread for C, C++ and linking. Node test linker options include
-sPTHREAD_POOL_SIZE=8 -sPROXY_TO_PTHREAD -sNODERAWFS -sEXIT_RUNTIME
-sINITIAL_MEMORY=134217728 -sSTACK_SIZE=2097152.

## Compatibility inventory

The name-level scan found 1597 unmatched internal call declarations.
Mono.WebBrowser accounts for 1339, mscorlib for 128 and System for 75.
A matching name does not establish correct overload resolution or behavior.
Native import concentrations include gdiplus, MonoPosixHelper, Cairo and
BTLS. Pin a matching upstream Mono runtime and run per-platform behavior
comparisons before claiming full compatibility.

## Local performance sample

Windows x64 Release on an i5-13600KF at d2f9257b. Medians of seven runs,
two identical calls serially versus two threads including thread startup.

| Backend | Iterations per call | Serial ms | Parallel ms |
|---|---:|---:|---:|
| AOT | 80000000 | 195.938 | 100.043 |
| Interpreter | 2000000 | 76.638 | 38.901 |

For 10000 retained leaves, seven batches of 100 uncontended full
collections had worst batch P99 of 0.089 ms and 0.057 ms respectively.
These timings exclude waiting for execution and do not predict large-heap
or contended pauses. The expanded test executable includes new fixtures,
so its size change cannot isolate runtime overhead.
