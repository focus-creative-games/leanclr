# Win64 LeanAOT 小方法内联与 GC 根记录优化 P1～P5

> [本分支实测（coreclr-minimal）](inline-coreclr-minimal-win64.md)。下文保留 mono-minimal 的原始报告。

分支为 mono-minimal，基于 P0 提交 `813774c7`。六个用例在两套编译器上均有收益。只将业务程序集配置为 AOT 时，六项加速比的几何平均值为 MSVC **37.77×**、Clang **54.69×**。已经把相应的六个 CoreLib 方法配置为 AOT 时，分别为 **3.28×**、**4.75×**。这些数字只适用于反复访问小方法的微基准，不能推算整套应用的加速比。

## 对照方法

沿用 [P0](inline-p0-win64.md) 的 Win64 主机、i5-13600KF、逻辑处理器 4、MSVC 19.44 /O2 /Ob2、Clang 21 clang-cl /clang:-O3、LLD 23.1.5、C++17 和 Mono 4.5 mscorlib。运行库使用对应编译器的 CMake Release，标记清扫 GC，关闭诊断、PGO 和 GC Debug。两边都没有开启 LTO。

同一份 IL 和同一版运行库。优化前给本次生成器传入 `--leanaot-disable-inline-calls`，优化后使用默认配置。各组均直接编译生成器输出，没有手工替换函数体。A 和 X 仅指定 AotBaseline，B 和 Y 额外指定 mscorlib 并按 XML 选择六个目标。A、B 为关闭，X、Y 为开启。这里的“已选”指所测目标已加入 AOT 计划，整库另做规模测试。

每轮打乱 48 个组合的顺序，每项启动新进程，首次调用后预热三次。A 组计时 8,388,608 次，其余组为 33,554,432 次。计时包含构造 64 项数据、循环、返回封装。每格报告 11 轮的中位数，单位 ns/元素。另测 137 次和不同种子，校验非整周期。每一组均检查 AOT 入口、独立计算的结果和计时段 GC 次数。共 576 次运行，全部通过，计时内无 GC。[首轮原始耗时](data/inline-calls-win64.csv)中保留未舍入数值，表内的加速比由未舍入值计算。

又用同一组二进制[独立复测](data/inline-calls-win64-repeat.csv) 576 次，全部校验通过。48 个组合的中位耗时相对首轮的绝对偏差中位数为 0.96%，最大为 3.77%。两轮共 1,152 次基准运行，未计入独立的压力和异常测试。

## MSVC

| 方法 | 未选前 A | 未选后 X | A/X | 已选前 B | 已选后 Y | B/Y |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| List.Count | 16.832 | 0.412 | 40.82× | 1.217 | 0.414 | 2.94× |
| List.get_Item | 24.656 | 0.505 | 48.86× | 6.941 | 0.505 | 13.75× |
| Nullable.HasValue | 17.434 | 0.540 | 32.30× | 1.255 | 0.547 | 2.29× |
| Nullable.GetValueOrDefault | 16.969 | 0.513 | 33.09× | 1.210 | 0.514 | 2.35× |
| Memory.Length | 19.704 | 0.479 | 41.15× | 1.219 | 0.483 | 2.53× |
| KeyValuePair.Value | 16.909 | 0.511 | 33.08× | 1.177 | 0.519 | 2.27× |

## Clang

| 方法 | 未选前 A | 未选后 X | A/X | 已选前 B | 已选后 Y | B/Y |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| List.Count | 14.715 | 0.324 | 45.41× | 1.016 | 0.326 | 3.11× |
| List.get_Item | 17.508 | 0.488 | 35.89× | 3.077 | 0.487 | 6.32× |
| Nullable.HasValue | 15.035 | 0.177 | 85.09× | 1.502 | 0.179 | 8.39× |
| Nullable.GetValueOrDefault | 14.529 | 0.231 | 62.94× | 1.034 | 0.231 | 4.47× |
| Memory.Length | 15.105 | 0.297 | 50.84× | 1.031 | 0.297 | 3.47× |
| KeyValuePair.Value | 13.874 | 0.230 | 60.28× | 1.046 | 0.232 | 4.50× |

## 实现范围与机器码

- P1、P2 在调用方 .cpp 的类型定义之后生成私有 `static inline` 函数，让编译器直接看到函数体。每个翻译单元去重，最多 256 个，全局最多 4,096 个。超限走原调用路径。X 组生成 6 个私有函数，不为它们新增运行时注册或泛型实例。Y 组保留原有 6 个注册方法，供反射等路径使用。
- 目前识别完整的字段读取、带常量掩码的读取、无参 int 常量、两个 int 的加减乘以及经 IL 形状校验的 Mono List 索引器。普通访问器支持标量和对象引用返回。整数运算沿用 IntegerMath。未覆盖任意方法体、循环、setter、通用嵌套包装和任意值类型返回。
- P3 仅在可证明没有 GC 安全点的表达式上跳过求值栈快照。可能进入 VM 的异常路径仍先记录原始栈。空接收者已知为 null 时不复制该槽，其他存活引用保持不变。没有改动 GC 的扫描策略。
- P4 使用接收者非空及无符号索引小于逻辑长度两个条件。正常路径直接取元素，越界在保存原始根后调用原始方法。异常辅助方法的元数据和内部根作用域因此留在慢路径。调用方仍可有一次性元数据解析，不能推断所有解析都已消失。
- P5 先确认真实 CoreLib、方法形态、泛型数量、开放签名和实参，再处理 Unsafe 的 SizeOf、As、AsRef、Add/Subtract、AddByteOffset、ByteOffset、AreSame、非对齐数值读写等部分重载，MemoryMarshal.GetReference 的两种 Span 参数，以及 RuntimeHelpers.IsReferenceOrContainsReferences 的标量和引用类型。非对齐读写使用 memcpy，排除 bool、托管引用和复合结构。已知封闭泛型值类型直接实现唯一接口且实现方法确定时，可将 constrained. 调用降为访问器。显式重写、复杂分派等维持原路径。
- 未选的应用依赖、显式方法禁用、NoInlining、同步方法、无法证明布局或目标的方法保守回退。XML 的程序集通配默认值只控制独立 AOT 选择。针对 mscorlib、类型或方法的排除会禁止相关私有方法体，已有的 Intrinsic 语义独立。启用诊断或 PGO 插桩时关闭本轮优化。统计写入 generic-aot-report.json 的 instruction_optimizations。

反汇编按最终链接 map 定位，只分析求和循环。A 组的桥接和 B 组的目标直调在 X/Y 的成功路径上均已消除，同时去掉了每次调用的根快照写入与返回状态判断。以下是 MSVC X 的 Count 热循环主体摘录。

```asm
and  eax, 0x3f
mov  rdx, qword ptr [r9 + 8*rax + 0x20]
test rdx, rdx
je   null_error
add  r8d, dword ptr [rdx + 0x18]
inc  ecx
cmp  ecx, r12d
jl   loop
```

Clang X 的 Item 先检查接收者再检查 List 的逻辑长度。若索引合法，直接跳到元素读取。后面的根写入和调用只在失败时执行。

```asm
test rdx, rdx
je   null_error
mov  r8d, edi
and  r8d, 0x3
cmp  r8d, dword ptr [rdx + 0x18]
jb   read_item
; snapshot and call original method
```

正式版保留了显式空接收者异常路径。P0 手写 Count 依赖合法输入，编译器能展开更多次，正式版仍有差距。后续值得优化已证非空的接收者，避免全局关闭空检查。当前结果支持继续将寄存器分配、常量折叠和循环展开交给 C++ 编译器。

## 生成成本与兼容性

对未筛选 mscorlib 交替运行四对独立 LeanAOT 进程，包含启动与写文件时间，取各组中位数。使用 Windows K32GetProcessMemoryInfo 的 PeakWorkingSetSize，每隔约 20 ms 采样一次。[原始数据](data/inline-corelib-cost-win64.csv)。

| 项目 | 关闭 | 开启 | 变化 |
| --- | ---: | ---: | ---: |
| 生成时间 | 5.9165 s | 6.0195 s | +1.74% |
| 生成进程峰值工作集 | 781.35 MiB | 779.63 MiB | −0.22% |
| .cpp 总大小 | 216.61 MiB | 216.33 MiB | −0.13% |
| 翻译单元 | 44 | 44 | 0 |

峰值变化很小，不能据此断言节省了内存。开启后共 698 个私有定义，2,654 个已选内联调用点，其中 53 个索引器，另有 879 个泛型 Intrinsic 调用点。泛型预算仍为 2,048。整库的 44 个翻译单元通过 MSVC /O2 编译、链接和 icall ABI 探针，也通过 Clang 语法检查。此项未逐个执行 CoreLib 方法。

在六项微基准中，未选 CoreLib 时 MSVC、Clang 的 EXE 分别缩小 1,024、512 字节。已选时分别缩小 512 字节、增大 512 字节。EXE 存在文件对齐，不能将这些变化等同于指令体积。热路径没有引入托管分配，私有函数的数量预算不代表任意工程的体积保证。

生成注册协议从 3 升至 4，在模块集合尾部增加一个可空指针。依赖 Mono CoreLib 方法体或新增 Intrinsic 时记录 16 字节 MVID，初始化时一次校验，缺失或不匹配则返回 BadImageFormat。部署新产物需要同步更新运行库，并在替换 mscorlib 后重新生成。新版运行库也能读取协议 3，同一个注册集合内禁止混用两个版本。使用原 P0 协议 3 的 MSVC 对象文件重新链接新运行库，Count 冒烟测试通过。

## 正确性与复现

[测试用例](../../src/benchmarks/il-families/InlineEdges.cs)在 MSVC 和 Clang 上分别测试仅业务程序集 AOT，以及选中 CoreLib 方法并启用引用泛型共享、轻量返回、packed int32、status out 的配置。四个组合都通过 Dispatch、Exceptions、Intrinsics、Roots，并验证替换为不匹配的 CoreLib 时启动失败。每组 Roots 在正式计时段强制收集 16,384 次，覆盖求值栈上的对象、数组内部引用、含引用结构体及 List 返回的引用。异常测试覆盖负索引、等于 Count 但低于 Capacity、int 极值、null、catch 和 finally。另检查了显式接口实现、虚方法、静态构造、整数溢出、负指针偏移、零长度切片尾地址和非对齐读写。仅测试编译时临时引用库公开了内部 Unsafe 类型，生成及执行用仓库原库。

使用与 P0 相同的 Win64 x64 VS 开发环境，同时需要 PowerShell 7 和 .NET 10 SDK。将 clang-cl、llvm-objdump 和 lld-link 放入 PATH，或用 LLD_LINK 指向兼容的链接器。P5_OUT 选空目录。

```powershell
$env:P5_OUT = "$PWD/out/inline-calls-repro"
python scripts/benchmarks/inline_calls.py --corelib-cost
python scripts/benchmarks/inline_calls.py --summary
python scripts/test/direct-calls.py --whole-corelib
```

[复现脚本](../../scripts/benchmarks/inline_calls.py)保留生成代码、每个调用者的 .asm、链接 map、原始采样及耗时 CSV。可用 `--reuse` 对同一组二进制再次测量。只测生成成本时可组合 `--summary --corelib-cost`。本轮只验证 mono-minimal 的 Win64 环境。
