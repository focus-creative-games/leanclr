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

A FIFO scheduler admits exclusive VM work and compatible heap workers.
An exclusive request drains active heap workers at loop safe points before
enumerating their stacks. Blocking monitors, unnamed event waits, sleep
and join release execution. Foreign calls require host cooperation.

The interpreter and LeanAOT classify methods before execution.

* Pure integer loops can use private storage without blocking collection.
* Loops confined to their object and array arguments claim the complete
  receiver set. Readers can share. A writer excludes overlapping claims.
* Reference traversals can discover aliases. These kernels synchronize
  through a common table of object locks, hold at most one lock and drop
  it before parking. Open and closed kernels cannot overlap when either
  writes. This conservative rule also protects mixed-backend access.
* Constructors and array allocation in a straight-line prologue stay
  exclusive. Such methods enter graph mode at a backward branch only
  when no branch can re-enter the prologue.

Eligible loops include instance methods, numeric fields and array elements.
General calls, allocations inside loops, EH, byrefs and unrecognized IL
remain exclusive. Allocation positions are spread over four parts of
each arena. The allocator can reuse all free space. Concurrency depends
on the workload. Locks may collide and pause time has no hard bound.

Thread priority is recorded without changing OS scheduling. Interruption,
abort, named events, mutex/semaphore waits, thread pools and incremental
GC are outside the validated subset.

Regenerate all AOT data and code together with the mono-full tool.
Protocol v2 stores version 2 above the low byte of the module protocol
word. The low three bits select the return ABI. Older versions are
rejected. Indirect calls use canonical typed entries. Host icalls need a
matching typed lite entry for direct AOT and an interpreter invoker.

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

## Shared heap performance

Windows x64 Release, i5-13600KF. Seven-run medians for two calls including
thread startup. Each call allocates one object and one array, then reads
and writes them in a loop. The two calls operate on disjoint objects in
the same heap. Iteration counts differ between backends.

| Backend | Iterations | 9d0e9538 serial / parallel ms | 7ca5facb serial / parallel ms |
|---|---:|---:|---:|
| AOT | 8000000 | 23.014 / 104.503 | 18.959 / 9.691 |
| Interpreter | 1000000 | 62.040 / 80.510 | 64.457 / 32.626 |

With three heap workers, one collector and 10000 retained objects, the
worst batch P99 from request to releasing execution was 0.178 ms for
AOT and 0.197 ms for the interpreter over seven batches of 100 collections.
This includes admission but excludes OS scheduling after release.
Throughput for shared mutable graphs and allocation-heavy workloads
cannot be inferred from the disjoint-object benchmark.

## Earlier scalar baseline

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
