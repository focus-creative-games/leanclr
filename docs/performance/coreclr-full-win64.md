# CoreCLR Full on Windows x64

The measurements compare F0 (06dde129) with e16ad32c on an i5-13600KF. Each cell shows median elapsed milliseconds from seven runs with CPU affinity mask 4 and shuffle seed 20261212. The managed fixture source, CoreLib hash, workload iterations and managed checksums match. The managed fixture binaries have different hashes. See the [F0 samples](data/coreclr-full-f0-win64.json) and [current samples](data/coreclr-full-current-win64.json).

| Workload | Interpreter F0 | Interpreter current | LeanAOT F0 | LeanAOT current |
| --- | ---: | ---: | ---: | ---: |
| Integer arithmetic | 46.746 | 42.379 | 2.135 | 2.172 |
| Array traversal | 47.660 | 46.222 | 0.552 | 1.092 |
| Delegate invocation | 618.645 | 640.548 | 2.853 | 3.640 |
| Object allocation | 9.942 | 10.548 | 4.037 | 4.674 |

Array traversal took 98% longer in LeanAOT and delegate invocation took 28% longer. These single-thread tests do not measure throughput gains under parallel execution. The interpreter executable grew from 1,191,424 to 1,242,112 bytes and the benchmark AOT executable from 1,605,120 to 1,695,744 bytes.

At 16,384 handles the median VM startup went from 27.09 to 27.67 ms, and explicit full collection went from 1.260 to 1.085 ms. Managed heap usage was 2,416,280 bytes in both runs. Peak process RSS went from 29,179,904 to 29,401,088 bytes.

## Incremental collection

Each [GC sample](data/coreclr-full-gc-win64.json) runs 100 collection cycles. The table reports the median of seven independent process results for each mode. Pause percentiles count individual slices. A cycle can require many slices.

| Roots | Collector | P99 pause (us) | Maximum pause (us) | Allocations/s | Peak RSS (bytes) |
| ---: | --- | ---: | ---: | ---: | ---: |
| 4,096 | Full | 477.7 | 538.7 | 2,612,385 | 60,833,792 |
| 4,096 | Incremental | 4.0 | 82.5 | 2,337,505 | 61,435,904 |
| 16,384 | Full | 3,901.4 | 4,049.5 | 1,770,943 | 167,993,344 |
| 16,384 | Incremental | 7.4 | 190.1 | 1,587,752 | 169,611,264 |

At 16,384 roots incremental collection completed all 700 cycles without falling back to full collection. It spent about 10% of allocation throughput and an additional 1.54 MiB peak RSS to reduce the median process maximum pause from 4.05 ms to 0.19 ms.
