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
abort and named synchronization primitives are outside
the validated subset.

## Mono platform services (M3)

Ship the target OS build of Mono's BCL. The repository contains Windows
assemblies. Unix FileSystem uses different native imports. Linux CI runs
the same service assertions on Debian Mono 6.12.0.199 and on both LeanCLR
backends. Set LEANCLR_MONO_BCL to a matching assembly directory and
LEANCLR_MONO_REFERENCE to the reference executable when running
scripts/test/aot-hotspots.py. Regenerate AOT modules against those DLLs.
The AOT fixture uses interpreted BCL code, including the scheduler.

The managed Mono work queue owns tasks and execution contexts. Native
workers attach on demand, reuse their VM context, and retire after 30
idle seconds. The initial maximum is 64. Minimum and completion-port
settings are configuration values. The pool has no adaptive controller
or native I/O completion port. Dispose timers and finish user work
before shutdown. Shutdown waits up to one second for the managed queue
to drain and the timer scheduler to reach its event wait. A blocked
callback can prevent shutdown. Once quiescent, the runtime closes
admission, unwinds the corlib scheduler and waits for worker detachment.
Application threads must still exit or detach before shutdown.

Coverage includes unnamed events, recursive mutexes, counting semaphores,
mixed waits, Task.Run, async continuations, WhenAll, faults, delays,
cancellation, timer changes, file and directory operations, UTF-8,
Gregorian formatting, currency, GZip, time, environment and current
process ID and working set. Windows and Linux use native file services.
Threaded Wasm runs the scheduling and culture tests. Mono 6.12.0.206
provides the locale tables. Non-Gregorian calendars, full collation,
external process control, named waits and network I/O need separate
validation. These tests do not establish parity for every BCL API.

Regenerate all AOT data and code together with the mono-full tool.
Protocol v2 stores version 2 above the low byte of the module protocol
word. The low three bits select the return ABI. Older versions are
rejected. Indirect calls use canonical typed entries. Host icalls need a
matching typed lite entry for direct AOT and an interpreter invoker.

## Mono BCL compatibility (M5)

The compatibility fixture runs the same managed assertions in upstream
Mono 6.12.0.199 on Linux and in LeanCLR with the target BCL assemblies.
The local Windows reference is Unity's Mono 6.13.0. The LeanCLR fixture
exercises both interpreter and generated application code with an
interpreted BCL.

| API area | Verified contract | Remaining differences |
|---|---|---|
| DNS | Local hostname and localhost address resolution | Aliases are empty. Reverse DNS and resolver-specific failures need a wider matrix. |
| TCP | IPv4 and IPv6 loopback where available, asynchronous accept and receive, GC during pending I/O, socket option round trip, read readiness polling and half-close | Vectored I/O, cancellation of already blocking syscalls, socket duplication and uncommon socket options remain outside the gate. |
| UDP | Loopback payload, source endpoint and receive timeout configuration | Multicast, broadcast behavior and IPv6 are unverified. |
| HTTP | Direct loopback HTTP with HttpWebRequest and HttpClient, and HTTPS with HttpClient over BTLS | Proxy discovery, HTTP authentication and pooling under load remain outside the gate. |
| Cryptography | SHA-256, HMAC-SHA256, AES-128 known answers, nonzero random bytes and BTLS certificate validation | OS certificate store integration, revocation and platform key management are outside the gate. |
| Dynamic code | Mono executes a DynamicMethod. LeanCLR reports NotSupportedException, which can be wrapped during static initialization. | Reflection.Emit, DynamicMethod and dependent libraries that require runtime code generation are unsupported. |
| External dependencies | Missing native and internal bindings report a managed error on the tested paths. | AppDomain creation and remoting, COM, registry, UI/web browser libraries, external process control and other native dependencies remain incomplete. |

Native networking is enabled for Windows and POSIX native builds. The
portable host and Wasm profiles require host-specific networking support.
Hosts must dispose sockets and finish outstanding callbacks before
shutdown. The IO selector batches readiness checks and releases VM
execution while blocked. The managed Mono work queue runs completions.

Set LEANCLR_MONO_MACHINE_CONFIG to the target Mono machine.config if the
application uses System.Configuration, such as for WebRequest prefixes.
The test fixture supplies a small config for its direct loopback HTTP
case. No external network, proxy, trust store, or machine-specific
configuration is needed for this test.

The Windows BCL name inventory at b72985ea reports 1556 unmatched
internal-call declarations, including 1339 in Mono.WebBrowser.dll,
119 in mscorlib.dll and 45 in System.dll. The inventory counts names
in the vendored assemblies. It also includes the facades and can miss
runtime or interpreter-provided bindings. It therefore serves as a
review queue and does not measure working APIs. Native imports require
separate signature, platform and end-to-end checks.

## Mono BCL follow-up

Reflection resolves methods and constructors on constructed generic
types, including closed method instantiations. The service fixture
checks generic collection access, atomic replacement with backup, UTC
file times, FileStream resizing and durable flush. It also checks region
data, common culture formatting and the POSIX default locale selected
by the host. Delegate BeginInvoke runs on the Mono work queue in this
profile. The work item publishes completion and signals the wait handle
before invoking the callback. EndInvoke waits for completion, applies
ref/out values or propagates a target exception.

### Native HTTPS

Configure the native runtime with `-DLEANCLR_ENABLE_MONO_BTLS=ON` and
provide libffi at build time. Build the pinned Mono BTLS library with
`python scripts/test/build-mono-btls.py --output out/mono-btls-native`.
That build includes ownership fixes for native trust and lookup objects.
Deploy the resulting library for the target architecture. Set `LEANCLR_MONO_BTLS_LIBRARY` to the
absolute path of that deployed library. Set `MONO_TLS_PROVIDER=btls` to
explicitly select the Mono BTLS provider. This configuration is available
for 64-bit native hosts. The portable and Wasm builds keep the existing
host adaptation boundary.

`scripts/test/mono-tls-contracts.py --library <path>` uses an ephemeral
loopback CA and server certificate. It validates an HTTPS response, an
untrusted issuer, an invalid hostname, cancellation, timeout and teardown
in both LeanCLR backends. The certificate trust change is confined to the
test process. The Linux CI fixture compares with the matching Debian Mono
runtime and BTLS library. The local Windows fixture uses the Windows Mono
BCL with a native BTLS build from upstream Mono source.

## Incremental mark and sweep (M4)

Full GC remains the default. Incremental collection is opt-in on the same
non-moving heap. Zero GC does not implement it. No AOT protocol change
is needed. Hosts can call leanclr_gc_begin once and leanclr_gc_step on
successive frames. See public/leanclr.h for status codes. Stats report
cumulative full fallbacks and the current or last cycle's peak page bytes.
Keep exclusive execution for each call and leave execution between slices
if other threads need to run. The host must continue stepping or request
full GC. Disabling GC cancels the cycle. Explicit GC.Collect stays synchronous.

The delayed write barrier records the address and value of each strong
reference as it is scanned. Dense reference arrays use contiguous snapshots
and scan at most 128 elements per work item. Before sweep the collector
enumerates roots again and compares all recorded slots, including nulls.
If a changed target extends the frontier, marking resumes and validation
repeats. Stable addresses and exclusive VM execution during validation
are essential. The journal covers changes by interpreter, generated code,
reflection, atomic exchange, interior pointers and native bulk stores.
Foreign writes outside the host execution contract remain invalid.

Marking may retain floating garbage until the next cycle. New allocations
during marking are traced through roots and edges. After the reachability
decision, weak handles are cleared before any mutator resumes and new
allocations are protected through the remaining sweep. Small arenas are
swept backwards. Large-object candidates are frozen before sweep.
Ephemerons and finalizer promotion preserve full GC ordering.

Time and work budgets are soft. One object, one array chunk, one arena
or one large-object release can exceed the budget. Root enumeration,
pending finalizers, the final journal comparison, ephemeron closure and
bitmap destruction are indivisible. Final comparison is linear in scanned
references. Pressure, insufficient journal/frontier storage or eight
unsuccessful remarks force full GC. The 16 MiB default page budget excludes
the mark bitmap, fixed cycle state and allocator overhead.

### Reproduction and measurements

Build the default hotspot fixture. Run verbose Release CTest with
LEANCLR_GC_BENCH=full and then inc in separate processes. Alternate the
order for seven pairs. Each process warms up then runs 100 cycles on
131072 retained leaves with 4096 replacements per cycle. The managed
soft limit is 8 MiB, the allocation threshold 512 KiB. Scheduling is
manual. Full collects at the end of each cycle. Incremental begins at
the start and steps after each 32 updates with a 2048-unit budget.
Throughput includes the workload, GC and measurement overhead. Timings
exclude acquiring execution. Process peak includes setup and test fixtures.

Windows x64 Release, i5-13600KF, 8980d2df. Medians of seven process
results. Times in ms, memory in MiB. Cycle P99 takes the longest pause
of each cycle before calculating the percentile.

| Backend | Mode | Pause P50 | P95 | P99 | Cycle P99 | GC total | Million updates/s | Managed peak | Process peak |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| LeanAOT | Full | 0.4672 | 0.5039 | 0.5493 | 0.5493 | 47.30 | 6.755 | 4.182 | 33.41 |
| LeanAOT | Incremental | 0.0045 | 0.0114 | 0.0505 | 0.1300 | 67.59 | 5.014 | 4.246 | 38.09 |
| Interpreter | Full | 0.4519 | 0.4933 | 0.5242 | 0.5242 | 45.84 | 5.077 | 4.182 | 33.25 |
| Interpreter | Incremental | 0.0044 | 0.0107 | 0.0505 | 0.1339 | 66.51 | 4.012 | 4.247 | 38.00 |

Incremental pages peaked at 1.059 MiB. No timed cycle fell back.
P99 journal and root recheck cost per cycle was 0.0885/0.0906 ms
and weak/finalizer closure 0.0014/0.0018 ms for AOT/interpreter.

The separate LEANCLR_THREAD_BENCH=1 test retains 10000 leaves and
runs three workers. Median P99 request-to-release latency was
0.311/0.325 ms for full GC and 0.234/0.224 ms per incremental step.
Acquiring execution accounted for P99 of 0.187/0.200 and
0.180/0.204 ms respectively. These measurements do not bound
scheduler latency, finalizer execution or large graph pauses.

## Verification

Run scripts/test/aot-hotspots.py with --all-protocols and separately
--gc-debug. Run scripts/test/aot-features.py for generics and EH.
Use LEANCLR_THREAD_BENCH=1 with verbose CTest for timing.
For Wasm threads, configure src/tests/aot-hotspots with the Emscripten
toolchain and the same generated source and managed fixture paths.
Use -pthread for C, C++ and linking. Node test linker options include
-sPTHREAD_POOL_SIZE=8 -sPROXY_TO_PTHREAD -sNODERAWFS -sEXIT_RUNTIME
-sINITIAL_MEMORY=134217728 -sSTACK_SIZE=2097152.

## Release validation (M6)

Run scripts/test/aot-hotspots.py to build the release test fixture and
run the standard cases. Run scripts/test/mono-soak.py with --seconds 86400
for the long run. Use a fresh --output directory to preserve evidence.
The runner starts four independent processes with their own heaps. The
AOT binary also exercises explicitly interpreted managed code.
Each binary spends a complete run in each collector mode.

The workload checks shared objects, managed worker joins, updates through
byref and native slots between slices, strong handles, weak references,
finalization, thread pool, timers, UDP and loopback HTTP. It runs full GC
at periodic checkpoints to measure retained heap and checks for growth
after warmup. JSON results include duration, cycles, managed bytes, RSS,
OS handles or descriptors, and fallbacks. A successful process must reach
runtime shutdown. The watchdog detects a stalled process from outside the
VM. The CI soak uses ten seconds per process. It checks the code path
and shutdown on each platform. Use the 24-hour result for release sign-off.

Linux ARM64 runs the Mono reference and LeanCLR with ASan/UBSan on a
native CI runner. Linux x64 also runs TSan. Windows x64 runs all AOT
return protocols. Validate Wasm single-thread and pthread builds
separately. Mobile and macOS ARM64 devices require separate host validation.

A host should install a file loader and any platform callbacks before
startup, use BCL binaries for its target, and regenerate matching AOT
modules. Attach every additional host thread before calling VM APIs.
Leave execution while waiting on native I/O and use strong handles across
that boundary. Pair every enter with a leave on a host-owned thread.
For incremental scheduling, start a cycle in exclusive execution,
call leanclr_gc_step in each available frame budget, and release execution
between slices. Dispose sockets and timers, finish callbacks, join worker
threads and detach secondary hosts before requesting shutdown.

### Windows release regression sample

At 36c5dc44, the M4 fixture repeated seven times on the same Windows x64
i5-13600KF. Values are medians. GC time is ms, throughput is million
updates/s and memory is MiB. Process RSS includes the expanded M5 fixture.

| Backend | GC | Pause P95 | Pause P99 | Max pause | Cycle P99 | Updates/s (million) | Peak managed | Peak process RSS |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| LeanAOT | Full | 0.554 | 0.595 | 0.606 | 0.595 | 6.295 | 4.422 | 42.98 |
| LeanAOT | Incremental | 0.011 | 0.046 | 0.217 | 0.202 | 5.016 | 4.486 | 47.55 |
| Interpreter | Full | 0.551 | 0.593 | 0.624 | 0.593 | 4.739 | 4.423 | 42.90 |
| Interpreter | Incremental | 0.011 | 0.046 | 0.219 | 0.201 | 3.941 | 4.487 | 47.43 |

The incremental runs had zero full fallback. With three contending heap
workers, request-to-release P99 was 0.463/0.431 ms for full GC and
0.233/0.249 ms per incremental step for AOT/interpreter. Compare identical
fixture revisions for a runtime-only regression. In these samples the
set of initialized BCL classes, retained roots and compiled application
methods grew between M4 and M6.

## Historical compatibility inventory before M3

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
