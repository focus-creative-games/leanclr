# Win64 解释器指令布局

最终版保留四档布局，并为 Win64 x64 Clang 保留各热点 handler 的独立派发末尾。相对重排前，26 个微基准的耗时比几何平均为 Clang 0.744、MSVC 0.904。Field 和 Float64 的 Clang 退化已消除。

按程序集内的静态出现次数给 LeanCLR 内部指令划档。扫描器枚举所有 MethodDef，包含构造函数、非公开方法和编译器生成的方法。每个有 IL 的方法体只计一次，分支和循环不按执行次数加权。扫描只读取、翻译方法体。计算频率时没有执行这些业务方法。

## 样本与覆盖率

| 程序集 | IL 方法体 | 成功翻译 | 全部 CIL | 成功翻译方法中的 CIL | 生成的内部指令 |
|---|---:|---:|---:|---:|---:|
| mscorlib |24,461|21,705|578,206|492,873|492,753|
| CoreRTS.Sim |536|507|10,231|9,861|9,744|
| CoreRTS.Session |168|168|4,643|4,643|4,550|
| CoreRTS.Mechanisms |4,902|4,898|161,659|161,581|159,920|
| 合计 |30,067|27,278|754,739|668,958|666,967|

使用仓库的 Mono 4.5 mscorlib 和本机同一套 CoreRTS Release 产物。四个程序集分别用 dnlib 复核了方法体数和 CIL 条数。无方法体的声明不计入分母。2,789 个未实例化泛型方法体的 85,781 条 CIL 已计入原始统计，缺少具体类型时不猜测其内部指令。其余方法全部翻译成功。按 CIL 数计，mscorlib 的翻译覆盖率为 85.24%，合计 88.63%。

## 划档规则

同一 CIL 可根据操作数类型、目标方法和平台变成不同的内部指令。扫描器使用 Win64 纯解释器配置，按翻译结果逐条计数，跳过 switch 的目标表。四个程序集直接相加，每个内部指令出现位置权重相同。mscorlib 占 73.88%，CoreRTS 占 26.12%。业务样本来自同一个游戏项目，不能代表所有应用。静态统计会低估重复执行的循环，也可能高估异常路径。未出现的指令包括其他平台或 AOT 配置专用指令。

按总次数降序累计。达到分档阈值的指令及与其同频的指令都归入当前档。档内按 XML 定义顺序编号。缺省或空白 priority 为 10000。枚举、尺寸表、computed goto 表和手写 handler 顺序一致。编译器仍可能合并或重排机器码基本块。运行时没有频率计数器或额外的派发层。

| 档位 | priority | opcode 范围 | 指令种类 | 静态次数 | 累计占比 |
|---|---:|---:|---:|---:|---:|
| 极高频 | 0 | 0–4 | 5 | 341,939 | 51.27% |
| 高频 | 100 | 5–43 | 39 | 259,271 | 90.14% |
| 中频 | 1000 | 44–117 | 74 | 59,195 | 99.02% |
| 罕见 | 10000（省略） | 118–409 | 292 | 6,562 | 100% |

极高频按次数排名为 LdLocI8、CallInterp、LdcI4I2、LdLocI4、LdfldI8。Win64 的 LdLocI8 也承载引用类型的参数和局部变量。罕见档有 136 种指令在样本中没有出现。

## 分档边界与性能（修复 Clang 派发之前）

频率排名只取自 DLL。用 26 个 IL 微基准比较累计占比边界，选择 Win64 MSVC 耗时最低的方案。基线是本分支 c3325b1c 的单级 16 位解释器。i5-13600KF，逻辑 CPU 2，Release x64，GC 调试关闭。两种编译器分别比较自身重排前后的解释器，同一份 AotBaseline.dll，每次 250,000 次迭代，种子 19，预热 3 次，每次 16,384 次。随机打乱用例与版本顺序，每次和 .NET 10 对照校验和。每个用例先取 5 轮耗时中位数，再求 26 个耗时比的几何平均。小于 1 表示更快。

| 累计占比阈值 | MSVC 19.44 switch | Clang 21 computed goto |
|---|---:|---:|
| 50 / 90 / 99% | 0.900 | 1.010 |
| 60 / 90 / 99% | 1.068 | 0.988 |
| 75 / 90 / 99% | 1.054 | 0.973 |
| 50 / 95 / 99% | 1.033 | 0.928 |
| 50 / 80 / 99% | 1.074 | 0.979 |
| 50 / 90 / 98% | 1.071 | 1.051 |

选定 50 / 90 / 99% 后重建并追加 5 轮。合并 10 轮重新取中位数，MSVC 耗时比为 0.907，Clang 为 0.999。MSVC 的 Boxing、Allocation 分别增加 3.8%、3.3%。Clang 的 Field、Float64 分别增加 51.8%、47.1%。这组测试没有显示 computed goto 的整体收益。布局和编译器对单项性能影响明显，不能据此推断真实业务的运行时间。见 [逐项对比](data/opcode-layout-win64/comparison.csv) 和 [全部计时样本](data/opcode-layout-win64/samples.csv)。

## Clang computed goto 退化分析与修复

对照同一套 Win64 Clang 21 Release 的四个版本。before 是原版，table 仅更新编号和相关生成表，保留原 handler 源码顺序。sorted 再按四档重排 handler。最终版在 sorted 基础上只改派发宏。按 PE 中跳转表的目标地址定位 handler，用 Capstone 反汇编并跟踪无条件跳转。以下按实际 IR 循环顺序累计，取对象非空、循环继续的路径，包含对齐 NOP，不含方法入口与退出。RVA 是相对映像基址的偏移。

| 循环 | 版本 | 每轮 x64 指令 | 其中 NOP | 跳往共享尾部的直接跳转 | 不同的间接跳转地址 |
|---|---|---:|---:|---:|---:|
| Field | before |133|0|13|3|
| | table |134|0|14|2|
| | sorted |144|15|9|2|
| | 最终版 |120|0|0|10|
| Float64 | before |136|1|14|3|
| | table |136|1|14|3|
| | sorted |144|14|9|3|
| | 最终版 |121|0|0|12|

两个循环每轮分别派发 15 和 16 次。四版保持相同的字段访问、空检查和双精度乘加语义。原版已经共享一部分尾部，退化不能单用跳转总数解释。

- Field 原版的 StfldI4 在 0x4e4b2 独立间接跳转。table 已把它并入公共尾部，sorted 在写完字段后从 0x4ac92 跳至 0x4e660，与其他操作共用 0x4e667 的间接跳转。
- Float64 的 MulR8 和 AddR8 仍执行 mulsd、addsd。变化主要发生在反复使用的局部变量和整数循环控制上。sorted 的 LdLocI4 / StLocI4 共用 0x4e63c，顺序执行 8 字节和 12 字节两段 NOP。AddI4 等操作也跳到 0x4e650 写回，穿过第二段 NOP。table 没有这组变化。
- 最终版在读取下一条 16 位 opcode 后，以空的 GNU 扩展汇编引用该值和编译期唯一的站点编号。汇编模板不生成指令，也没有内存屏障。Clang 在各热点 handler 内直接生成取码和索引跳转，例如 AddI4 从 IP+8 取码，推进 IP，再在 0x4acc0 间接跳转。没有改动四档顺序、IR 编码或运行时数据结构。

共享跳转点使不同操作的后继集中在同一个分支地址，可能降低间接分支预测准确率。额外填充与跨块跳转也改变前端取指。反汇编和对照实验能定位到编译器生成的派发布局，但没有硬件计数器数据来分摊预测失败、取指和对齐各自的成本。

只在 Win64 x64 Clang computed goto 下启用。该版 Clang 的 .text 从 551,015 增至 557,367 字节，EXE 增长 6,144 字节。MSVC 的 559,503 字节 .text 修复前后逐字节一致。其他编译器版本仍可能做不同的块合并。

反汇编包含循环顺序、RVA 和指令字节，见 [原版](data/opcode-layout-win64/dispatch/clang-before.txt)、[仅改编号](data/opcode-layout-win64/dispatch/clang-table.txt)、[重排后](data/opcode-layout-win64/dispatch/clang-sorted.txt)、[修复后](data/opcode-layout-win64/dispatch/clang.txt)。

## 派发修复后的复测

同机同核，沿用上文的 IL、编译器、预热和种子。Field、Float64 各 300 万次，Boxing、Allocation、NewArray 各 25 万次，其余各 100 万次。9 轮随机交错测试，两种编译器各测 before、sorted 和最终版。两个目标用例另测 Clang table。全部 1,422 个样本都验证了纯解释器入口和 .NET 校验和。表中为 ns/循环迭代的中位数。

| 编译器与用例 | before | table | sorted | 最终版 | 相对 sorted |
|---|---:|---:|---:|---:|---:|
| Clang Field |8.184|9.829|11.922|8.052|−32.5%|
| Clang Float64 |8.890|9.230|12.548|8.374|−33.3%|
| MSVC Field |18.062|—|16.521|16.346|−1.1%|
| MSVC Float64 |20.722|—|17.294|17.553|+1.5%|

Clang 的 Field 在 table 阶段已变慢，Float64 的大幅退化发生在 handler 重排后。最终版的 26 项中位数均低于 before 和 sorted。几何平均耗时相对两者分别下降 25.6% 和 25.4%。MSVC 相对 before 下降 9.6%，其中 Boxing、Allocation 耗时上升 0.9%、1.5%。MSVC 相对 sorted 的差异属于相同机器码下的测量波动。结果限于这台机器和这些微基准。

验证包括 7 项生成器测试，以及 MSVC 和 Clang 各 42 项运行时回归测试。见 [逐项中位数](data/opcode-layout-win64/dispatch/summary.csv)、[原始计时与校验和](data/opcode-layout-win64/dispatch/samples.csv)、[二进制大小与哈希](data/opcode-layout-win64/dispatch/artifacts.json)。

复测时把各版 Release 的 il-interp.exe 放在同一目录下，子目录名见哈希表。before 使用 c3325b1c。sorted 使用当前布局和 c3325b1c 的 interpreter.cpp，table 在 sorted 上另用 c3325b1c 的 interpreter_handlers.inc。clang 和 msvc 子目录放最终版。执行 `python scripts/benchmarks/compare_dispatch.py out/performance/il-array-allocator/managed out/priority-check out/dispatch-results`。

## 复现静态统计

从仓库根目录运行以下 PowerShell 命令。将 `$dllDir` 指向业务程序集目录。省略三个业务 DLL 参数即可仅统计 mscorlib。扫描器检查编译时的 opcode 定义哈希，重新生成后再次扫描须先重建。

```powershell
cmake -S src/benchmarks/il-families -B out/census -A x64 -DLEANCLR_BENCH_GENERATED_DIR=unused
cmake --build out/census --config Release --target opcode-census
python scripts/benchmarks/opcode_census.py out/census/Release/opcode-census.exe "$dllDir/CoreRTS.Sim.dll" "$dllDir/CoreRTS.Session.dll" "$dllDir/CoreRTS.Mechanisms.dll" --output out/census/data --apply
scripts/generator/gen_ll_opcodes.bat
python -m unittest discover -s src/generator
```

省略 `--apply` 只输出统计。扫描结果包含 [输入哈希与覆盖率](data/opcode-layout-win64/coverage.csv)、[CIL 频数](data/opcode-layout-win64/cil.csv)、[内部指令频数及优先级](data/opcode-layout-win64/ir.csv)。扫描器另输出 skipped.csv，逐方法列出未翻译的 token、CIL 条数及原因。
