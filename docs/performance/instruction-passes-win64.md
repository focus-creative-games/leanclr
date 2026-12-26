# LeanCLR P0～P3 指令优化实测

开发分支为 `mono-minimal`，基于 `28928c19`。本次只做 [开发计划](../instruction-optimization-plan.md) 的 P0～P3。三项优化默认启用，可独立关闭。

## 结论

- 非 Nullable 值类型的泛型判空专测由每次分配 24 B 降至 0 B。分支和比较两种写法耗时分别下降 95.9% 和 95.8%。生产者有副作用或抛异常时依然执行。
- `typeof(Quad)` 和 `typeof(T)` 的热路径耗时分别下降 62.7% 和 61.6%。首次调用包含模块和类型初始化等成本，变化落在测量离散范围内。
- 解释器在 mscorlib 的 21,705 个可翻译方法中消除 4,847 条重载，最终字节码少 38,776 B。临时池逐方法用量一致。MSVC 和 Clang 的原 26 项耗时比几何平均分别下降 1.34% 和 0.92%，幅度较小，不能推算为业务提速。
- **保留问题**　扩充测试程序集后的 AOT `Boxing` 用例在三次测试中均变慢。31 轮四组对照中双开比双关慢 6.0%。这是需要真实对象身份的路径，未被折叠。下文列出机器码和独立产物对照。

[逐项 CSV](data/instruction-passes-win64.csv) 含九轮全表、十五轮复测、输入、分配量、入口字节码和首次调用。耗时按每轮该项的中位数汇总，MAD 为各轮与中位数之差的绝对值的中位数。变化率为开启耗时除以关闭耗时再减一，负数表示更快。

## 方法

Win64，i5-13600KF，MSVC 19.44.35230 Release switch、Clang-cl 21.0.0 Release computed goto，LeanAOT 原生部分使用 MSVC。关闭 GC debug 的计时进程固定在逻辑 CPU 2。各变体使用相同的 Framework CSC 优化程序集，dnlib 补入精确的 IL 边界，.NET 10 计算期望校验值。该次 DLL 的 SHA-256 为 `8221daeb2410797b69a314b9b291c5829b3971e9a9d9b8029c1cde657705f110`。

- 解释器对照复用同一个 exe，关组在翻译前设置 `--no-passes`。LeanAOT 对照在生成阶段分别关掉或开启两项优化，保留相同的运行时及解释回退设置。基线为当前实现的关闭态，未用旧版本二进制。
- 先检查全部 34 项的两态结果，另用偶数输入覆盖跳入模式中间的另一条边。32 个计时项含原 26 项和 6 个专测。每轮打乱用例顺序并随机决定每对的先后，每次新建进程。先单次调用，再预热 3 次，每次最多 16,384 次迭代。计时用种子 19，通常 50 万次，分配及判空项 12 万次，类型项 15 万次。验证入口模式、校验值及计时段 GC 次数为零。
- 九轮后对所有慢于 3% 的项及四个解释器重点项复测十五轮。普通项延长至 200 万次，分配项至 40 万次。CSV 的 `samples` 和 `repeat` 分开保留。普通项 `off_ns/on_ns` 为 ns/次，mscorlib 行为全部方法首次翻译耗时之和，单位 ns。托管字节为一次计时调用的总增量，未扣除宿主返回值。
- 专测衡量整个循环，包括依赖链、调用和保留结果的开销。关闭优化时原代码可能给出非空假设，但已经执行装箱。优化后 C++ 编译器可以继续折叠常量，专测倍数不代表通用装箱开销。

## P1 解释器

`InstructionPasses::run` 在基本块完成发射且尚未定址时执行。只删相邻 `StLocI4/LdLocI4` 或 `StLocI8/LdLocI8` 中的第二条，并要求两个槽位完全互逆。保留写局部变量本身。参数和局部变量位于求值栈基址以下，当前发射器的正常局部读写不会产生同槽自复制。窄整数、不同宽度、跨块、调试符号及需要 AOT 异常恢复映射的方法不改写。原地压紧指针列表，时间 O(N)，附加空间 O(1)。没有在派发循环增加判断，没有变更 opcode、handler、分支补丁或原 IL 的 PGO 计费。

| 15 轮复测，ns/次 | MSVC 关 → 开 | 变化 | Clang 关 → 开 | 变化 |
|---|---:|---:|---:|---:|
| Copy32 | 24.305 → 23.126 | −4.85% | 11.279 → 11.382 | +0.91% |
| Copy64 | 30.472 → 26.896 | −11.73% | 11.078 → 10.638 | −3.97% |
| Convert | 34.241 → 32.261 | −5.78% | 14.607 → 13.054 | −10.63% |
| Switch | 33.295 → 33.083 | −0.64% | 21.031 → 18.866 | −10.29% |

Copy32 和 Copy64 的循环每次均少执行 1 次重载，200 万次迭代各减少 200 万次派发。这个数字来自直线循环的指令差与迭代次数，没有在正式 handler 中插桩。入口字节码分别从 216、248 B 降至 208、240 B。Clang Copy32 两次结果接近持平。Clang 首轮慢于 3% 的各项在延长复测后均低于该阈值。

| mscorlib 指标 | 关 | 开 |
|---|---:|---:|
| 可翻译方法 / 有方法体的方法 | 21,705 / 24,461 | 21,705 / 24,461 |
| 低级指令数 | 492,753 | 487,906 |
| LdLocI4 / LdLocI8 | 36,945 / 101,824 | 35,069 / 98,853 |
| 最终字节码 B | 3,902,612 | 3,863,836 |
| MSVC 翻译 ms，中位数 ± MAD | 129.42 ± 5.11 | 125.97 ± 2.84 |
| Clang 翻译 ms，中位数 ± MAD | 135.05 ± 15.38 | 126.94 ± 10.22 |
| 单方法临时池已用峰值 B | 595,064 | 595,064 |
| 单方法临时池容量峰值 B | 823,296 | 823,296 |

跳过 2,756 个开放泛型方法。翻译时间含类初始化和方法解析相关成本，未观察到明确增加。临时池单独在 MSVC 测试副本中于 `build_interp_method_info` 返回后遍历该方法 MemPool 各 Region，分别求和 `cur` 与 `size`。包含翻译过程中连带触发的方法，两次各 21,763 条记录逐条相同。容量不含分配器头及 Region 结构，不能等同进程峰值。

## P2 和 P3 LeanAOT

规则在泛型展开后只读当前块内至多三条指令。匹配失败沿用单条发射，成功时复用分支栈传递、根快照、静态构造和异常发射。每次生成的统计位于 `generic-aot-report.json` 的 `instruction_optimizations`。候选数只包含块内满足前瞻形状的发射点，不能换算成动态频率。

| 9 轮，ns/次，中位数 ± MAD | 关 | 开 | 变化 |
|---|---:|---:|---:|
| BoxBranch | 19.702 ± 1.163 | 0.803 ± 0.016 | −95.93% |
| BoxCompare | 19.832 ± 2.898 | 0.835 ± 0.017 | −95.79% |
| TypeExact | 110.521 ± 8.194 | 41.271 ± 0.722 | −62.66% |
| TypeGeneric | 111.695 ± 2.100 | 42.875 ± 1.945 | −61.61% |

**判空**　23 处候选折叠 16 处。4 处引用走已有引用转换，3 处 Nullable 保留原路径。只在结果唯一用途为判空且类型确定时丢弃已求出的栈值。保留生产者、异常、分支目标和顺落边。每个判空专测的 12 万次循环均从 2,880,024 B 降至 24 B，扣除一次宿主返回值装箱后为零。与此对照，需要逃逸的对象仍有独立身份。

**类型对象**　10 处候选融合 9 处，拒绝同名用户方法。只接受核心库的静态 `System.Type.GetTypeFromHandle(System.RuntimeTypeHandle)`。从已解析类型走 `Reflection::get_klass_reflection_object`，沿用规范化和缓存，不在每个调用点持有托管指针。保留 System.Type 初始化和原调用 IL 偏移。两项稳态均只分配一次 24 B 的宿主返回值。新进程首次调用 TypeExact 从 307.5 降至 301.2 μs，TypeGeneric 从 307.3 降至 302.6 μs，包含首次宿主调用、静态初始化等开销。

**机器码与体积**　用 MSVC 链接 MAP 和 x64 反汇编核对，带 MAP 的两份 .text 均与对应计时产物逐字节一致。按相邻符号范围去掉尾部 INT3 填充，Choose&lt;uint&gt; 从 45 条指令降到 7 条，Present&lt;uint&gt; 从 48 条降到 4 条，均无装箱调用。TypeExact 的类型获取改为直接调用反射帮助函数。该方法另有类型比较等调用，不能把整段方法计为无桥接。生成的 .cpp 总量从 676,116 减至 653,940 B，原生 .text 虚拟大小从 605,839 减至 603,279 B。九轮生成进程耗时含 dotnet 启动和文件写入，双关 576 ± 59 ms，双开 617 ± 69 ms，中位数上升约 7.1%，差值小于 MAD。未独立隔离生成器内部耗时。

### 非目标项复查

原始 26 项在扩充程序集中的 AOT 耗时比几何平均下降 0.77%。DivRem 和 Virtual 延长复测未复现超过 3% 的退化。普通 Boxing 将对象交给 Keep 后再拆箱，不能消除对象。九轮慢 6.74%，十五轮慢 9.37%。单独增加 31 轮，固定 60 万次迭代，随机交错四个二进制，结果如下。

| LeanAOT 开关 | Boxing ns/次，中位数 ± MAD | 每次迭代分配 |
|---|---:|---:|
| 双关 | 19.793 ± 0.928 | 24 B |
| 只开判空 | 21.341 ± 1.533 | 24 B |
| 只开 typeof | 19.756 ± 0.766 | 24 B |
| 双开 | 20.987 ± 0.994 | 24 B |

Boxing 和 BoxValue 双关、双开的入口 RVA 均为 0x4D70 和 0x4720，各有 104 和 38 条指令。Boxing 反汇编的差异在相对调用和 RIP 相对数据地址。Keep 从 RVA 0xA870 移至 0xA470，装箱和拆箱帮助函数也发生移动。只编译未经扩充的原始 26 项时，P2/P3 候选均为零，开关两态生成的 10 个 C++ 源文件和头文件逐字节一致。结果与扩充程序的布局影响相符，尚未定位到具体硬件原因。保留可独立关闭的开关，未为单一基准硬编码对齐。

## 验证与复现

- 正确性对照覆盖类型与方法泛型、嵌套含引用结构体、枚举、数组、Nullable 空与零、引用空与非空、逃逸、带副作用及抛异常的生产者、目标类型静态构造、重复调用和类型身份。手写 IL 固定长短 brtrue/brfalse、beq/bne.un、ceq/cgt.un、非空栈、dup 及跳入模式中间。PassIL 两条路径校验值分别为 25 和 26。
- PGO 和 GC debug 同开，运行时回归通过 43/43，含 IL 边界、错误输入、模糊测试冒烟、GC 和 profile。复制消除单测覆盖禁用、不同槽、不同宽度、窄读、计费屏障和跨块。两种解释器加载同一 Roslyn DLL 时，无符号为 216 → 208 B，有 Portable PDB 为 216 → 216 B，校验值一致。该测试验证了回退，未逐行比对调试器源码定位。
- 热点测试在普通版与 GC debug 版各运行默认协议、优化返回协议和引用泛型共享，分别验证解释器与 AOT，共 12/12。覆盖 GC 后引用、类型身份和异常移交。独立 Retry 程序在生成的单个类型查找点首次返回 OutOfMemory，托管代码捕获后重试并验证身份。该测试模拟查找错误，不通过耗尽系统内存触发。
- 环境需要 x64 VS 开发者终端、CMake、Ninja、Clang-cl、Framework CSC、PowerShell 7、Python 3.10+ 和 .NET 10。可用 `CLANG_CL` 指定编译器路径。在仓库根目录依次运行以下命令，数据位于 `out/instruction-passes`。内存池探针和 MAP 反汇编为独立诊断，常规脚本不改运行时源码。

```powershell
python scripts/benchmarks/instruction_passes.py
python scripts/benchmarks/instruction_passes.py --repeat
python scripts/benchmarks/instruction_passes.py --isolate
python scripts/benchmarks/instruction_passes.py --summary
python scripts/benchmarks/instruction_passes.py --original
python scripts/benchmarks/instruction_passes.py --pdb
python scripts/benchmarks/instruction_passes.py --retry
python scripts/test/aot-hotspots.py --all-protocols
python scripts/test/aot-hotspots.py --all-protocols --gc-debug
cmake -S src/tests/runtime-regressions -B out/instruction-passes/reg -A x64 -DLEANCLR_ENABLE_PROFILE=ON "-DLEANCLR_TEST_DLL_DIR=$PWD/src/libraries/mono-4.5"
cmake --build out/instruction-passes/reg --config Release --parallel 4
ctest --test-dir out/instruction-passes/reg -C Release --output-on-failure
```

LeanAOT 分别用 `--leanaot-disable-box-null-folding` 和 `--leanaot-disable-typeof-fusion` 关闭规则。解释器宿主可在开始翻译前将 `interp::InstructionPasses::enabled` 清零。已生成或已翻译的方法不受后续配置改变影响。
