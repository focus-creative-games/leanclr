# LeanAOT 诊断空闲路径优化与 Win64 复测

仅修改 mono-minimal。对照基线为 D0～D2 首版 `cdb8581c`。所有“变化”均指耗时变化，负值为耗时下降。

**同核交错运行 26 个指令族，FULL 未开会话相对同版 OFF 的开销从 +6.80% 降至 +0.66%，达到 3% 的设计目标。** 直接对比新旧 FULL，几何平均耗时下降 5.14%。Allocation 下降 37.87%，Calls 下降 15.90%，Generic 下降 21.06%。仍有局部退化，尤其是 ByRef 和 Interface。精确计时仍适合限定窗口使用。

[全模式矩阵](data/diagnostics-optimized-win64.csv) · [新旧 AOT 交错原始数据](data/diagnostics-aot-comparison-win64.csv) · [六项串行复测](data/diagnostics-optimized-recheck-win64.csv) · [MSVC 纯计数单独复测](data/diagnostics-basic-comparison-win64.csv) · [使用指南](../diagnostics.md) · [复测脚本](../../scripts/benchmarks/diagnostics.py)

## 同核交错对照

在同一个逻辑处理器上，按固定种子打乱用例和五个构建的运行顺序，各测九轮。每次使用相同的托管 DLL，先取每项 ns/op 中位数，按未舍入数值算比值。Allocation、NewArray、Boxing、DiagMixed 和 EhThrow 每次 16 万次迭代，其余每次 160 万。紧凑版指新 FULL 打开 `--leanaot-diagnostics-compact`。最后两列分别以旧 FULL 和新 OFF 作分母。

| 用例 | 旧 OFF | 旧 FULL | 新 OFF | 新 FULL | 紧凑版 | 新 FULL 对旧 FULL | 新 FULL 对新 OFF |
|---|---:|---:|---:|---:|---:|---:|---:|
| Allocation | 22.637 | 35.161 | 21.531 | 21.844 | 26.869 | -37.87% | +1.45% |
| ArrayLoad | 1.640 | 1.667 | 1.697 | 1.647 | 1.615 | -1.16% | -2.93% |
| ArrayStore | 0.822 | 0.885 | 0.823 | 0.831 | 0.827 | -6.12% | +0.99% |
| Boxing | 22.470 | 23.762 | 19.956 | 20.852 | 24.658 | -12.25% | +4.49% |
| Branch | 0.398 | 0.419 | 0.400 | 0.459 | 0.475 | +9.54% | +14.90% |
| ByRef | 1.255 | 1.549 | 1.204 | 1.473 | 1.550 | -4.87% | +22.37% |
| Calls | 0.844 | 0.977 | 0.821 | 0.822 | 0.954 | -15.90% | +0.13% |
| Cast | 1.786 | 1.769 | 1.861 | 1.822 | 1.805 | +2.99% | -2.09% |
| Checked | 1.002 | 1.030 | 1.038 | 1.020 | 1.022 | -1.00% | -1.72% |
| Convert | 4.298 | 4.138 | 4.248 | 4.251 | 4.361 | +2.75% | +0.09% |
| Delegate | 4.085 | 4.524 | 5.273 | 4.612 | 4.854 | +1.95% | -12.53% |
| DiagMixed | 23.218 | 28.095 | 24.061 | 26.884 | 26.326 | -4.31% | +11.73% |
| DivRem | 3.774 | 3.592 | 3.443 | 3.569 | 3.477 | -0.63% | +3.65% |
| EhNormal | 0.998 | 1.056 | 1.044 | 1.047 | 1.100 | -0.86% | +0.34% |
| EhThrow | 33.976 | 28.807 | 29.022 | 29.031 | 28.546 | +0.78% | +0.03% |
| Field | 0.820 | 0.835 | 0.839 | 0.833 | 0.869 | -0.24% | -0.75% |
| Float32 | 1.460 | 1.473 | 1.457 | 1.546 | 1.400 | +4.95% | +6.10% |
| Float64 | 1.451 | 1.502 | 1.535 | 1.444 | 1.444 | -3.89% | -5.93% |
| Generic | 0.829 | 1.039 | 0.827 | 0.820 | 1.050 | -21.06% | -0.82% |
| Int32 | 1.060 | 1.013 | 1.119 | 1.001 | 1.016 | -1.24% | -10.56% |
| Int64 | 0.994 | 1.031 | 1.007 | 1.115 | 1.014 | +8.13% | +10.75% |
| Interface | 5.341 | 6.471 | 5.174 | 5.895 | 6.258 | -8.90% | +13.94% |
| NewArray | 42.788 | 47.650 | 41.722 | 44.384 | 47.217 | -6.85% | +6.38% |
| StaticField | 0.976 | 0.820 | 0.828 | 0.865 | 0.851 | +5.45% | +4.51% |
| Struct | 9.359 | 8.998 | 9.116 | 9.252 | 8.965 | +2.83% | +1.50% |
| Switch | 1.937 | 2.382 | 2.533 | 1.920 | 2.051 | -19.41% | -24.21% |
| Virtual | 4.814 | 5.997 | 5.278 | 5.150 | 5.418 | -14.13% | -2.42% |

- Allocation 在新 FULL 的 21.844 ns/op 已接近新 OFF 的 21.531 ns/op。紧凑版为 26.869 ns/op，表明仅消除空构造函数的冗余工作就有收益，独立的空闲路径进一步减小了差距。
- 紧凑版相对新 OFF 的 26 项几何平均为 +4.46%。默认选择分离路径，以适度增加的代码体积换取低于 3% 的平均开销。
- ByRef 相对旧 FULL 快 4.87%，相对新 OFF 仍慢 22.37%。RefStep 每次进入仍有检查、栈帧和寄存器保存，内存读改写还有数据依赖。Interface 相对新 OFF 仍慢 13.94%。DiagMixed 另测，未计入 26 项，保留跨后端进入和退出开销。
- 不把单次或亚纳秒用例的小幅差异解释成稳定收益。九轮逐轮计算的几何平均差值在 −4.10% 到 +9.96% 之间。主结论使用预定的逐项中位数口径，无法保证每一轮或所有应用都低于 3%。

## 为什么没开会话也会慢

用 MSVC x64 Release 编译同一份 IL 的 OFF、FULL 和紧凑版，按 COFF 符号和重定位对照 `AotBaseline.method_body_part1.obj`。下表是注册入口静态指令条数，包含该符号内错误分支和填充，不含分开的追踪函数。它衡量入口复杂度，不能直接当作实际执行条数，也不能代替整个文件大小。

| 方法 | 旧 OFF | 旧 FULL | 新 OFF | 新 FULL | 新 FULL 紧凑版 |
|---|---:|---:|---:|---:|---:|
| Allocation | 93 | 125 | 93 | 99 | 125 |
| NewBox | 68 | 99 | 63 | 80 | 102 |
| Box::.ctor | 12 | 64 | 4 | 15 | 24 |
| Keep | 34 | 66 | 34 | 41 | 66 |
| Calls | 51 | 74 | 51 | 54 | 74 |
| Step | 7 | 34 | 7 | 18 | 34 |
| RefStep | 7 | 34 | 7 | 18 | 34 |
| Virtual | 116 | 142 | 116 | 120 | 142 |
| Box.Apply | 7 | 34 | 7 | 18 | 34 |

### Allocation 有三处额外工作

1. 原先循环内的 NewBox 和 Keep 调用前分别在 +0xF4 和 +0x145 检查票据。空闲时会跳过 site_v1，但保留分支、寄存器占用和保存恢复。新版在方法入口 +0x29 检查 active，空闲循环从 +0xE0 开始，直接调用 NewBox 和 Keep，回边不再检查票据。
2. 旧 OFF 的 NewBox 已内联空构造，旧 FULL 在 +0x10F 仍调用 Box::.ctor。原因之一是原先在指令降低前统一插入调用点和 GC 根快照。System.Object::.ctor 本身已消除，留下的 site_v1 却使编译器仍需保留可被外部观察的根范围和根链更新。旧 FULL 构造函数使用 `sub rsp, 0x80`，还保存三个非易失寄存器。
3. 现在只对确认会被消除的核心库 System.Object 无参实例构造直接调用省去伪调用点。若仍可能有空引用检查或 EH 移交，根快照继续保留。NewBox 在 +0xC9 调用原有分配器，+0xDC 重新检查 active，空闲时跳过 +0xF0 的 Box::.ctor_traced。真实派生构造函数在开启时仍进入调用树。分配器、对象大小和成功分配的字节计数均未修改。

### 短调用对额外分支敏感

以下是 Calls 正常循环的关键指令。符号按重定位简写，省略部分返回值检查及异常分支。旧 FULL 空闲时 je 仍被执行，并不会真正调用 site_v1。

```asm
; 旧 FULL
85  test rbx, rbx
88  je   97
8A  mov  edx, 5
8F  mov  rcx, rbx
92  call site_v1
97  mov  edx, ebp
99  lea  rcx, [rsp+20h]
9E  call Step
; ...
B3  jl   85

; 新 FULL 空闲路径
62  mov  edx, edi
64  lea  rcx, [rsp+20h]
69  call Step
; ...
7D  jl   62
```

新 FULL 的 Calls 空闲循环与新 OFF 都是相同的 9 条指令序列，寄存器分配也相同。Step 自身仍必须在入口判断是否采集。旧 FULL 要保存 rbx 和 rdi，并在进入和退出时处理票据。新 FULL 的 Step 只保存 rbx，进行一次 active 检查。空闲分支直接做乘加，采集分支才调用 Step_traced。仍存在 32 字节调用保留区及保存恢复开销。虚调用和委托还要经过分派桥，子方法入口不能直接沿用调用方启动时的状态。

### 分离范围和语义

- 限定最多 64 字节 IL、4 个含 this 参数、3 个调用点。优先选择不超过 32 字节且最多 12 条指令的小方法。FULL 还选择含回边和调用的紧凑方法。带 EH、calli、tail 前缀或 switch 的方法保持单份实现。分离前先应用用户过滤规则。
- 生成器只维护一份语义代码，使用 C++ 模板分别实例化空作用域和真实采集作用域。保留已注册的入口签名、NoInlining、泛型实例上下文和 status-out 输出参数。静态描述、元数据缓存和方法体 ID 共用。每次进入独立选路，未缓存跨调用的会话状态。
- 不分离的方法保留原有 RAII 和移交票据。若更关心程序大小，可加 `--leanaot-diagnostics-compact`，它保留全部探针并关闭路径分离。

## 全模式矩阵

三种引擎各自与本轮相同引擎的 OFF 比较。九轮，每个用例取 ns/op 中位数，再对常规 26 项的中位数比值取几何平均。正数是耗时增加。idle 是已编译但未启动。纯计数构建对应 CSV 中的 LITE，即默认 BASIC。带栈构建对应 CSV 中的 BASIC，即 BASIC 加 LEANCLR_BASIC_STACK。三组进程并发、各自固定在独立逻辑处理器。微基准受布局、频率、进程调度影响，负值不视为诊断带来的收益。

| 配置 | MSVC switch | Clang computed goto | MSVC AOT | 会话字节 |
| --- | ---: | ---: | ---: | ---: |
| OFF | 基准 | 基准 | 基准 | 0 |
| 纯计数构建，idle | +1.92% | -0.34% | -2.05% | 0 |
| 纯计数构建，COUNTERS | +1.42% | -0.09% | -0.50% | 21564 |
| 带栈构建，idle | -7.40% | -0.18% | -1.24% | 0 |
| 带栈构建，COUNTERS | -9.33% | -0.31% | -0.89% | 21564 |
| 带栈构建，STACK | +0.53% | +12.77% | +93.04% | 93240 |
| FULL，idle | -7.92% | -0.98% | -0.62% | 0 |
| FULL，COUNTERS | -8.21% | +0.49% | +0.36% | 21564 |
| FULL，INSTRUMENT | +32.64% | +58.07% | +180.95% | 494648 |

按[设计预算](../profiler-and-diagnostics-design.md)，三个引擎的 FULL 空闲与纯计数开启分别满足 3% 和 2% 目标。纯计数空闲的 MSVC 解释器在并发矩阵中为 +1.92%，超过 1% 目标。为此单独运行 26 项、九轮、同一逻辑处理器的 MSVC 复核，纯计数空闲为 +0.64%，开启为 −2.10%。复核中空闲的 DivRem 仍为 +12.03%，开启的 Cast 为 +11.10%。复测未稳定重现整体超标，保留两组结果。此项测量没有更改解释器热点。

若以相同二进制的 idle 为基准，会话本身的增量如下。

| 配置 | MSVC switch | Clang computed goto | MSVC AOT |
| --- | ---: | ---: | ---: |
| 纯计数构建，COUNTERS | -0.49% | +0.26% | +1.58% |
| 带栈构建，COUNTERS | -2.08% | -0.13% | +0.35% |
| 带栈构建，STACK | +8.56% | +12.97% | +95.46% |
| FULL，COUNTERS | -0.31% | +1.48% | +0.99% |
| FULL，INSTRUMENT | +44.05% | +59.63% | +182.69% |

下表按每次循环迭代计 ns/op。DiagMixed 在 AOT 宿主中为 AOT → 解释器 → AOT，单独列出，不计入几何平均。

| 引擎及用例 | OFF | 纯计数版 COUNTERS | 带栈版 STACK | FULL idle | FULL INSTRUMENT |
| --- | ---: | ---: | ---: | ---: | ---: |
| MSVC switch / Calls | 24.38 | 24.37 | 31.25 | 23.77 | 73.98 |
| MSVC switch / Field | 19.55 | 21.47 | 19.26 | 17.29 | 19.64 |
| MSVC switch / Allocation | 70.69 | 67.35 | 99.88 | 82.60 | 233.86 |
| MSVC switch / DiagMixed | 32.42 | 32.52 | 52.71 | 30.24 | 136.92 |
| Clang computed goto / Calls | 13.14 | 12.17 | 21.07 | 13.97 | 61.41 |
| Clang computed goto / Field | 7.99 | 7.95 | 8.17 | 7.99 | 7.94 |
| Clang computed goto / Allocation | 46.48 | 46.52 | 71.23 | 48.57 | 189.20 |
| Clang computed goto / DiagMixed | 18.88 | 17.81 | 35.27 | 20.66 | 108.59 |
| MSVC AOT / Calls | 0.80 | 0.82 | 19.19 | 0.82 | 58.49 |
| MSVC AOT / Field | 0.82 | 0.82 | 0.84 | 0.84 | 0.85 |
| MSVC AOT / Allocation | 22.34 | 22.16 | 82.81 | 24.34 | 215.51 |
| MSVC AOT / DiagMixed | 22.73 | 22.81 | 54.36 | 26.99 | 140.13 |

以下是 26 项中相对 OFF 耗时增幅最大的用例。

| 配置中最慢的相对变化 | MSVC switch | Clang computed goto | MSVC AOT |
| --- | ---: | ---: | ---: |
| 纯计数构建，idle | Switch +20.35% | ArrayLoad +7.55% | Cast +3.45% |
| 纯计数构建，COUNTERS | ArrayLoad +17.69% | NewArray +12.76% | Virtual +14.04% |
| FULL，idle | Allocation +16.85% | Interface +9.12% | ByRef +17.36% |
| FULL，INSTRUMENT | Allocation +230.84% | Calls +367.51% | Generic +7330.18% |

### 逐调用事件

各格为 INSTRUMENT → INSTRUMENT 加 EVENTS 的 ns/op，两边均为 2,000 次迭代。每次 Calls 迭代增加一对进入与退出。诊断缓冲保存 16,384 条记录，不含排空和磁盘写入耗时。

| 引擎 | Calls | DiagMixed | Field | Allocation |
| --- | ---: | ---: | ---: | ---: |
| MSVC switch | 71.40 → 104.25 | 127.15 → 194.55 | 17.50 → 20.00 | 211.60 → 286.20 |
| Clang computed goto | 60.00 → 90.75 | 110.15 → 154.25 | 8.15 → 10.10 | 181.75 → 250.95 |
| MSVC AOT | 59.00 → 83.55 | 129.70 → 173.90 | 1.80 → 3.55 | 193.70 → 265.95 |

AOT Calls 的逐调用事件相对纯计时多约 24.55 ns/op。INSTRUMENT 长测中每次 Calls 约 58.49 ns，主要成本仍是逐次记录时间及调用路径。此阶段对主动计时和时间线按每次调用的额外开销评估，不套用 FULL 空闲时的 3% 预算。线上若只需要总量，优先使用纯计数版本。

### 单独串行复核

对上轮关注的六项各做 15 轮长测，首列数字是 OFF 中位数，后三列相对 OFF。该表与并发矩阵独立，不用其中更好的数替换主测。

| 引擎及用例 | OFF ns/op | 纯计数 idle | 纯计数 COUNTERS | FULL idle |
|---|---:|---:|---:|---:|
| aot Allocation | 20.6544 | +6.78% | +4.89% | +6.65% |
| aot Boxing | 19.5413 | +0.95% | +3.54% | +1.94% |
| aot StaticField | 0.8257 | +1.28% | +0.54% | +0.94% |
| clang Calls | 12.7568 | -4.21% | -3.55% | +9.36% |
| msvc Calls | 24.6363 | +0.36% | +1.75% | -6.82% |
| msvc Field | 18.9994 | +5.57% | +5.00% | -9.99% |

AOT StaticField 的纯计数差异在本轮长测收敛至 +0.54%。AOT Allocation 的 FULL 空闲在此表仍高 6.65%。Clang Calls 的 FULL 空闲仍高 9.36%，解释器执行代码未在本轮修改。

## 内存与二进制体积

会话数据结构和容量未变，运行期间不扩容。未启动时会话分配 0 B。纯计数 21,564 B、栈 93,240 B，均小于 256 KiB。精确计时 494,648 B，事件配置 1,655,864 B，均低于 4 MiB。这是会话原生申请字节，不是整个进程 RSS。计时样本均无 GC，同引擎同工作量下核对了相对 OFF 的托管堆增量。没有额外的逐对象字段或按方法分配的会话缓存。

下表为 PE .text 虚拟字节数 / exe 文件字节数，包含静态链接的测试宿主。

| 引擎 | OFF | 纯计数构建 | 带栈构建 | FULL |
| --- | ---: | ---: | ---: | ---: |
| MSVC switch | 563472 / 875008 | 571903 / 884736 | 578479 / 891904 | 578463 / 891904 |
| Clang computed goto | 565447 / 841216 | 572583 / 848384 | 578503 / 854528 | 578487 / 854528 |
| MSVC AOT | 593104 / 909824 | 601535 / 919040 | 616719 / 943616 | 622399 / 949760 |

在 54 个 AOT 方法体中，带栈构建分离了 19 个，FULL 分离了 31 个。FULL 的方法覆盖率仍是 54/54，调用点从 78 减为 75。相比旧 FULL 的 614,975 / 941,056，新 FULL 的 .text 增加 7,424 B（1.21%），exe 增加 8,704 B。新紧凑版为 613,631 / 939,520。分离后的采集路径可能增加原生调用栈，实际深度取决于编译器内联，本次未测原生栈高水位。大项目的代码大小须按实际分离比例评估。

## 正确性验证与复测

- 五组 CTest 通过，包含 OFF、纯计数、带栈、FULL、FULL 与 PGO 加共享泛型及优化返回协议。默认构建、紧凑、强制空引用检查、仅过滤 DiagLeaf 均编译并运行。
- 常规交叉验证 150 组。另对 11 个方法比较分离与紧凑模式的调用树、调用点、次数、错误、移交、泛型身份及分配归因。核对 EH 不分离，NoInlining 保留，OFF 不产生方法探针，启用空检查时仍保留构造函数的 GC 根。
- 7 次 Allocation 迭代得到 22 次调用，顺序为入口一次，NewBox、Box::.ctor、Keep 各七次。NewBox 自身分配 168 B，构造函数的父节点和 newobj 的 IL 位置正确。选择性插桩仅覆盖 1/54，未插桩父调用不生成伪节点。
- FULL、PGO 与 GC_DEBUG 组合的 43 项原生回归全部通过。另以 clang-cl 编译 FULL AOT，28 个用例各跑 idle 和逐调用事件，共 56 项校验通过。Clang 的计时数据仅指 computed goto 解释器。

同一份托管 DLL，Windows x64 Release，i5-13600KF，MSVC 19.44、clang-cl 21。沿用[首版方法和预热口径](diagnostics-win64.md)。本轮 6,885 个矩阵样本、360 个长测复核样本、1,215 个 AOT 新旧交错样本以及 702 个 MSVC 纯计数复核样本。全部校验 .NET 10 结果，主测逐样本检查后端、GC、会话守恒和零丢失。

```powershell
python scripts/benchmarks/diagnostics.py
python scripts/benchmarks/diagnostics.py --skip-build --verify-only
python scripts/benchmarks/diagnostics.py --recheck
python scripts/benchmarks/diagnostics.py --compare-basic
python scripts/benchmarks/diagnostics.py --compare-aot
llvm-objdump -dr --no-show-raw-insn --x86-asm-syntax=intel out/diag/FULL/il-aot.dir/Release/AotBaseline.method_body_part1.obj
```

首条命令从头构建。复现新旧比较时应先保留 `cdb8581c` 的 OFF、FULL 宿主为 `out/diag/before-OFF/il-aot.exe` 和 `out/diag/before-FULL/il-aot.exe`，用同一个 managed 目录生成新旧代码，避免跨 MVID 测试。已生成并构建各档位时，首条命令加 `--skip-build`。反汇编对各构建替换相应目标文件，按方法 token 及重定位查找调用点。
