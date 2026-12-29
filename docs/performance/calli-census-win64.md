# LeanAOT native calli 签名扫描 · Win64

## 结论和适用范围

在 .NET 10.0.8 的 `System.Private.CoreLib` 上，旧版把所有能调用到 native `calli` 的泛型方法纳入展开，超过 2,048 个闭合方法就终止。独立副本将实例上限提高到 65,536、深度保持 32 后，`coreclr-minimal` 仍触发预算异常。新版在原始预算下完成生成，两个 CoreCLR 分支都扫描到 20 个固定签名位置，泛型展开数为 0。

测试将核心库作为显式 `-a` 输入，与由 `SpanCases.cs` 编译的 `AotBaseline` 一起生成 C++。XML 选择应用程序集和核心库中的 `System.Version.get_Major/get_Minor`、`Span<T>` 与 `ReadOnlySpan<T>` 的部分方法。签名扫描覆盖整个输入 IL，包括被排除或回退解释执行的方法。生成器保留原有的内建绑定、特殊指令降低及回退策略。检查了两个 Version getter 的 C++ 定义。本文没有验证无筛选的整库 AOT 或整个核心库的运行时行为。

在 CoreCLR 的 20 个位置中，12 个受支持的位置去重成 6 个 ABI 桥。其余 8 个各有 4 个使用 `CallConvMemberFunction` 和 `CallConvSuppressGCTransition`，清单中保留不支持的诊断。Mono 的 `mscorlib` 没有 native `calli` 位置。运行时 ABI 和动态签名支持范围保持原样。

## 生成耗时与峰值内存

Windows x64，Intel Core i5-13600KF，Release 生成器运行于 .NET 8.0.34，使用 .NET 10.0.204 SDK 的 Roslyn 编译测试输入。旧版使用各分支修改前的源码构建。按表中顺序，基线分别为 `47fdd7af`、`d6656c2d`、`c3d76a42`、`4f56cf76`。

每个场景每版预热 1 次、测量 5 次，交替顺序，分支间串行。每次使用新进程，统计从启动到退出、包括写入文件的墙钟时间和 Windows 内核记录的进程峰值工作集，取各自中位数。时间单位为秒，内存单位为 MiB。表中变化率用未舍入的数据计算。工作集包括 CLR 和生成器，不等同于托管堆分配量。原始记录见 [CSV](data/calli-census-win64.csv)。

### 显式加入核心库

两条 CoreCLR 基线均在 5 次测量中全部失败，时间和工作集仅覆盖到失败为止。新版均为 5/5 成功。两条 Mono 分支前后均为 5/5 成功。

| 分支 | 旧版耗时 | 新版耗时 | 耗时变化 | 旧版峰值 | 新版峰值 | 峰值变化 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| mono-minimal | 1.588 | 1.276 | -19.7% | 196.9 | 184.0 | -6.6% |
| mono-full | 1.611 | 1.297 | -19.5% | 197.1 | 190.0 | -3.6% |
| coreclr-minimal | 2.000（失败） | 1.586 | — | 269.5 | 252.6 | — |
| coreclr-full | 2.045（失败） | 1.726 | — | 269.3 | 252.8 | — |

### 同时含固定签名和开放签名

输入为 `CalliTests` 和 `CalliILTests`，使用普通 AOT 生成，核心库仅作为依赖。每个分支两版都完成全部测量。每个分支生成的 `calli_bridges.cpp` 在优化前后逐字节一致。Mono 共 27 个桥，CoreCLR 共 28 个桥。新版每个分支均有 2 个泛型相关位置、6 个不同的闭合方法、最大深度 2。

| 分支 | 旧版耗时 | 新版耗时 | 耗时变化 | 旧版峰值 | 新版峰值 | 峰值变化 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| mono-minimal | 0.466 | 0.451 | -3.4% | 75.8 | 75.9 | 0.1% |
| mono-full | 0.457 | 0.459 | 0.3% | 75.8 | 75.9 | 0.1% |
| coreclr-minimal | 1.082 | 1.072 | -1.0% | 122.8 | 116.3 | -5.2% |
| coreclr-full | 1.103 | 1.085 | -1.7% | 122.8 | 116.3 | -5.3% |

Mono 核心库场景耗时下降约 19.5% 至 19.7%，峰值工作集下降 3.6% 至 6.6%。混合场景变化较小，Mono full 的耗时中位数增加约 0.3%，两个 Mono 分支的峰值各增加约 0.1 MiB。5 次测量不足以区分这些小幅波动与稳定的性能变化。

## 实现与验证

- 固定签名按 IL 位置解析一次，ABI 继续按全局键去重。没有泛型相关位置时不分配反向调用图、闭合实例集合和展开队列。依赖程序集按被引用的泛型定义去重扫描，支持多层转发。
- 仅沿传递开放类型参数的边反向标记相关方法。泛型函数中的已闭合调用可以独立作为起点。用类型节点处理字段访问触发的静态构造和虚方法，避免在同类型成员间建立成对的边。按广度优先遍历闭合上下文。
- 独立参数 `--calli-max-generic-instances` 和 `--calli-max-generic-depth` 默认分别为 2048 和 32。超限会报告参数、实际值、上限和目标方法。零值是严格上限，负值报错。常规泛型 AOT 配额保持独立。
- 每个分支运行 10 项扫描检查，覆盖零预算、托管函数指针、固定签名扩张递归、混合签名、跨程序集多层转发、重复调用、只在返回值中出现泛型参数、字段触发的静态构造及虚方法、精确上限和真正的无限扩张。解释器仅桥接与普通 AOT 各通过 16 项 CTest，另外通过 .NET 10 对照。CoreCLR full 采用 `LEANCLR_EXECUTION_PROFILE=FULL`。Mono full 的测试改用该分支当前的 `top()` 读取两类参数根。

## 扫描优化时的 C++ 编译检查

用 MSVC x64 Release、C++17 和各分支对应的运行时头文件，对筛选场景生成的每个翻译单元进行对象文件编译。四个分支的 `calli_bridges.cpp` 均编译成功，应用方法、模块注册等文件也通过。**完整编译仍有阻塞**。CoreCLR 的 `System.Exception.IsImmutableAgileException` 包装对普通返回值使用了 `.cast<bool>()`，Mono 的 `System.RuntimeType.GetNestedTypes_native` 等包装参数与原生接口不一致。若沿用测试宿主专用的 `FORCE_PINVOKE_INTERNAL=1`，还会与 Windows 或 CRT 的导入声明冲突。

旧版在签名扫描之前已经写出核心库方法文件。逐分支校验该文件的 SHA-256，前后完全相同。上述问题独立于签名扫描，本轮未调整原生绑定生成。没有将筛选场景计作完整链接或运行通过。

## 后续 icall 修复与验证

修复后在同一 Win64 筛选场景重新生成并编译，Mono 两个分支各通过 10 个翻译单元，CoreCLR 两个分支各通过 9 个。上表保留扫描优化时的原始测量。

- Mono 对齐托管实例参数、静态方法参数及按引用传递的输出参数，修正解释器取参偏移。嵌套类型查找也会读取成员列表的大小写匹配模式。
- CoreCLR 在编译期将普通值和 `void` 转为成功结果，原样传递已有的 `RtResult` 和 `RtResultVoid`。分别匹配字符串分配和 GC 的不同签名，显式适配字段句柄、元数据输出指针及线程实例。QCall 只允许按完整签名匹配直接调用。资源名查询和当前方法查询使用 VM 调用器，线程让出保留直接调用。
- [直接调用验证](../../src/tests/direct-calls/README.md) 在 Windows 另行生成筛选后的核心库，编译、链接包装代码并运行原生边界测试。独立检查直接调用点，并运行解释器及 AOT 对照。测试采用常规 Win64 配置，未强制将所有系统 P/Invoke 静态链接，也没有运行整库的每个方法。

## 复现

在各分支根目录准备对应的旧版 Release LeanAOT，包含同目录的依赖文件。可从上述基线导出 `Directory.Build.props` 和 `src/leanaot` 到独立目录，构建 `src/leanaot/LeanAOT/LeanAOT.csproj`。CoreCLR 分支需预置 .NET 10.0.8 win-x64 的运行时目录。使用 PowerShell 7 执行以下操作。

```powershell
# Mono
pwsh -NoProfile -File src/tests/calli/verify-native.ps1

# CoreCLR（full 分支追加 -Full）
$env:LEANCLR_NET10_RUNTIME_DIR = "$PWD/out/net10-runtime-win-x64/runtimes/win-x64/lib/net10.0"
pwsh -NoProfile -File src/tests/calli/verify-native.ps1 -RuntimeDir $env:LEANCLR_NET10_RUNTIME_DIR

# 两个系列都在完成对应验证后执行
python scripts/benchmarks/calli_census.py --baseline "out/calli-census/baseline/out/dotnet/LeanAOT/Release/net8.0/LeanAOT.dll" --runs 5
```

脚本会生成筛选规则、逐次日志、生成物和 `out/calli-census/measurements.json`，每次进程限时 60 秒。只有旧版 CoreCLR 的已知泛型预算异常会被列为可记录的失败，其余错误会中止测量。
