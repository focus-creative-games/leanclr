# CoreCLR Full F0 基线

`coreclr-full` 从 `910ad310` 建立 Full 构建入口。F0 的 `FULL` 和 `MINIMAL`
均使用单线程执行及现有标记清扫收集器。Full 配置要求 CoreCLR .NET 10 BCL 和原生宿主，
Wasm 使用单线程对照配置。后续阶段的性能报告以这里的同一负载和指标作对照。

## 构建与验证

`coreclr-full` CMake preset 使用独立的构建目录。新增的
[Full CI](../.github/workflows/coreclr-full-f0.yml) 配置 Windows x64、Linux x64、
Linux ARM64 和 Linux x64 ASan/UBSan，执行 Full 解释器、LeanAOT 和共享库宿主 ABI 验收。
F0 使用 .NET SDK 10.0.204 和固定 SHA-256 的 .NET 10.0.8 CoreLib。Linux 的 CI 配置
沿用已验证的 64 位 Windows-flavor 托管运行时包作为 LeanCLR 测试输入。
原版 .NET 对照执行所在平台安装的同版本运行时。

| 本地验收 | 结果 |
| --- | --- |
| Windows x64 Full runtime preset | 构建成功，拒绝 portable 和 Mono 两种不匹配组合 |
| Windows x64 Full 和 Minimal 解释器 | 各 100 项托管用例、6 项原生契约、CoreLib 布局拒绝 |
| Windows x64 Full LeanAOT | 默认与优化返回协议各 100 项 |
| Windows x64 Full 共享库宿主 ABI | 14 项 |
| Wasm32 单线程对照 | 100 项 LeanAOT 用例及 6 项原生契约 |
| Win64 性能工具 | 13 个基准在原版 .NET、解释器和 LeanAOT 中校验和一致 |
| CoreLib 来源校验 | x64、x86 包与 CoreLib 哈希通过，篡改的缓存包被拒绝 |

独立工作流经过 YAML 和 PowerShell 语法验证。此提交留在本地供审阅，尚无该工作流的远程结果。

## Win64 性能基线

Intel Core i5-13600KF，MSVC 19.44.35230，CMake 3.29.5，Release，使用默认 GC
诊断配置。每组 7 个独立进程样本，绑定同一逻辑 CPU，按固定随机顺序交替执行各配置。
托管基准在测量段前预热，所有配置的迭代次数和校验和相同。
表内为中位数毫秒，原版 .NET 作为同负载行为参考。

| 负载 | 迭代次数 | Minimal 解释器 | Full 解释器 | Minimal AOT | Full AOT | 原版 .NET 10 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 整数运算 | 1,200,000 | 47.052 | 46.746 | 2.176 | 2.135 | 2.008 |
| 数组遍历 | 5,000 轮，每轮 256 个元素 | 47.827 | 47.660 | 0.554 | 0.552 | 0.655 |
| 委托调用 | 500,000 | 619.918 | 618.645 | 3.086 | 2.853 | 0.234 |
| 对象分配 | 120,000 | 9.396 | 9.942 | 4.194 | 4.037 | 1.248 |

| 资源负载 | Minimal | Full |
| --- | ---: | ---: |
| VM 初始化中位数，ms | 27.236 | 27.094 |
| 全量 GC 暂停中位数，ms | 1.194 | 1.260 |
| GC 前托管堆，bytes | 2,416,280 | 2,416,280 |
| GC 前进程峰值工作集，bytes | 29,179,904 | 29,179,904 |
| 解释器 runner，bytes | 1,191,424 | 1,191,424 |
| LeanAOT runner，bytes | 1,605,120 | 1,605,120 |

资源探针使用 8,192 个堆对象和 16,384 个句柄。初始化只计
`Runtime::initialize`，全量 GC 计释放测试句柄后的第一次显式收集。
内存取这次收集前，二进制大小包含 runner 和链接的运行时。
F0 的 Full 和 Minimal 仍使用同一套执行代码，组间微基准波动仅用于建立测量基线。
[Win64 原始样本](performance/data/coreclr-full-f0-win64.json)

## 本地复现

```powershell
cmake -S src/runtime --preset coreclr-full -A x64
cmake --build out/cmake/runtime/coreclr-full --config Release --parallel 4

$runtime = python scripts/dotnet10/fetch-corelib.py --rid win-x64 --verify-pinned
python scripts/dotnet10/integration.py --execution-profile FULL --runtime "$runtime" --reference-version 10.0.8
python scripts/dotnet10/integration.py --execution-profile MINIMAL --runtime "$runtime" --reference-version 10.0.8 --output out/net10-full-f0/minimal-interp
python scripts/dotnet10/aot-contracts.py --execution-profile FULL --runtime "$runtime"
python scripts/dotnet10/aot-contracts.py --execution-profile FULL --variant optimized --runtime "$runtime"
python scripts/dotnet10/engine-contracts.py --execution-profile FULL --runtime "$runtime" --shared

foreach ($profile in 'FULL', 'MINIMAL') {
    $name = $profile.ToLowerInvariant()
    $bench = "out/net10-full-f0/$name-bench-final"
    ./scripts/dotnet10/perf-bench.ps1 -ExecutionProfile $profile -ReferenceVersion 10.0.8 -RuntimeDir "$runtime" `
        -ReportDir $bench -AotOutputDir "$bench/generated" -NativeInterpBuildDir "out/net10-full-f0/$name-interp/native" `
        -NativeAotBuildDir "$bench/native-aot" -Benchmarks @('IntegerArithmetic','ArrayTraversal','DelegateInvoke','ObjectAllocation')
}

python scripts/dotnet10/resource-budget.py --runtime "$runtime" --samples 7 `
    --runner out/net10-full-f0/full-interp/contracts/Release/net10-resources.exe `
    --baseline out/net10-full-f0/minimal-interp/contracts/Release/net10-resources.exe `
    --output out/net10-full-f0/resource-comparison.json
```

`perf-bench.ps1` 每次收集一个托管性能样本。性能表重复执行同一批运行命令，
采样时跳过构建，按原始数据中的 `shuffle_seed` 和 `affinity_mask` 交替运行。
资源表取 `resource-budget.py` 的 16,384 句柄档位。

## Full-profile cryptography dependency

Linux builds of the .NET 10 Full profile require the OpenSSL development package (libssl-dev on Ubuntu). Windows uses BCrypt for hashing and entropy, and SChannel for TLS.

Linux Full uses the .NET 10.0.8 native globalization library and system ICU for culture-sensitive operations. Native builds locate the library through `dotnet --list-runtimes`. Cross-builds can set `LEANCLR_GLOBALIZATION_LIBRARY` to the target library. Deploy `libSystem.Globalization.Native.so` on the native loader search path alongside the system ICU libraries.


Linux Full uses the 10.0.8 Linux builds of `System.Net.Security.dll` and `System.Security.Cryptography.dll` with the pinned CoreLib. Run `python scripts/dotnet10/prepare-full-runtime.py --corelib-dir <verified-win-x64-runtime>` to assemble the directory for both LeanAOT and the runtime loader. For cross-builds, pass the target runtime directory with `--platform-dir`. The build resolves `libSystem.Security.Cryptography.Native.OpenSsl.so` alongside `libSystem.Globalization.Native.so`. Deploy both shims and matching system OpenSSL libraries.

The Linux adapter negotiates fresh TLS sessions. Managed TLS session-cache callbacks require a reverse-call bridge, so cross-connection session resumption is disabled. HTTP connection reuse remains available. Linux local time uses the host's current-year offset and transition rules. Windows registry time-zone history is outside this adapter's coverage.

## Full 原生平台能力与边界

| 能力 | Windows x64 | Linux x64 / ARM64 | 测试入口 |
| --- | --- | --- | --- |
| 托管线程、等待与异步 | 原生线程、等待与完成端口 | 原生线程、等待与完成队列 | WorkerLifecycle、Monitor、WaitHandles、PoolDispatch、RegisteredWait、Timers、BackgroundShutdown |
| 共享堆与 GC | 解释器、LeanAOT，全量与增量收集 | 同一执行和 GC 协议 | ParallelArrays、ParallelGraphs、GcContracts 和原生 GC 契约 |
| 文件与本地时间 | Win32 文件与时区接口 | POSIX 文件接口，按主机当前年份转换时区和夏令时 | FileRoundTrip；Linux 逐月对照四个时区 |
| DNS、TCP、UDP、异步 Socket | Winsock 与完成端口 | POSIX Socket 与事件循环 | Dns、Loopback、Datagrams、AsyncConnect、AsyncSocket |
| HTTP/1.1 与 HTTPS 客户端 | SocketsHttpHandler、SChannel、系统证书库 | SocketsHttpHandler、OpenSSL、Linux 证书库 | Http、Tls；独立 CA、主机名、信任链、取消、超时和连接释放 |
| 密码学与区域设置 | BCrypt、Windows 区域设置 | .NET OpenSSL 与 globalization 原生库、ICU | Hash、Entropy、Culture |

Full 首版的目标平台为表中的三个原生目标。Wasm 运行单线程 Minimal 回归。HTTP/2、HTTP/3、TLS 服务端和客户端证书认证均在上述契约的覆盖范围之外。Linux TLS 当前采用完整握手，跨连接的会话恢复仍有差异。Linux 时间契约覆盖当前年份，未覆盖历史时区规则。各平台的实测结果以对应提交的 CI 为准。[Full 工作流](../.github/workflows/coreclr-full-f0.yml) · [性能数据](performance/coreclr-full-win64.md)
