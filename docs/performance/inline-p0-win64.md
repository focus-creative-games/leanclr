# Win64 LeanAOT 内联实验 P0

> [本分支实测（coreclr-minimal）](inline-coreclr-minimal-win64.md)。下文保留 mono-minimal 的原始报告。

[后续 P1～P5 正式实现及复测](inline-calls-win64.md)涵盖默认开启后的性能、整库生成成本和 GC 压力验证。下文保留原始实验。

在 mono-minimal 的 `18ff8f1d` 上，建议优先做**小方法按需 AOT、函数体可见性和 GC 根记录优化**。五个简单访问器在两款编译器下都可以由 C++ 编译器完成内联和返回协议消除。暂缓通用 IL 内联、常量传播等 Pass。索引器仍需要专门处理冷路径。

## 性能结果

每项为 11 轮中位数，单位为 ns/元素，越小越好。计时覆盖整个求和及其准备工作，反映热数据下的循环吞吐量，不能当作单条指令延迟。[原始采样](data/inline-p0-win64.csv)保留每一轮数据。各格中位绝对偏差与中位数之比最高约为 5.5%，小幅排名差异不宜外推。

另从空目录[独立复跑](data/inline-p0-win64-repeat.csv)，两轮各 1,008 次运行，全部通过校验，计时内未发生 GC。84 个调用者反汇编文件逐字节一致。各格中位耗时相对首轮的绝对偏差中位数为 1.28%，83 项低于 5%。最大偏差发生在 Clang E 组 Item，复测为 1.988 ns，G 为 0.927 ns，结论保持一致。

| 组 | 调用者可见的目标 | 控制变量 |
| --- | --- | --- |
| A | 仅业务程序集 AOT | 未选中 mscorlib，调用生成的桥 |
| B | 另一个 .cpp 中的泛型 AOT 函数 | XML 选中六个目标，确认生成六个泛型方法体，常规直调 |
| C | B 加跨单元优化 | 只给调用者与泛型函数体两个翻译单元开启 MSVC /GL + /LTCG 或 Clang full LTO，运行库保持不变 |
| D | 同一翻译单元可见的 static inline 定义 | 私有副本来自 B 的原始生成函数体，包含原有根记录、元数据和异常处理 |
| E | 同 D，改为 static __forceinline | 只改变内联提示 |
| F | 手写调用点的 C++ 快路径 | 保留相同容器、索引、循环和累加，直接读字段。Length 保留掩码，Item 按无符号索引检查逻辑长度，越界走原始方法 |
| G | E 加一项根记录对照 | 五个叶子调用只去掉调用者在该点的根快照。Item 只把被调用者的根作用域移入 ThrowHelper 分支，保留调用者快照和元数据初始化 |

D/E/G 保留 B 的独立方法用于注册，测试调用方使用独立的私有定义和索引器元数据缓存。这是可见性实验，不能用其文件体积推算未来 InlineOnly 的成本。F/G 仅修改实验生成物，使用已知布局和已验证的输入，未作为运行时实现交付。

### MSVC 19.44.35230，/O2 /Ob2

| 方法 | A 桥 | B 直调 | C LTO | D inline | E 强制 | F 手写 | G 根对照 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| List.Count | 16.405 | 1.202 | 0.801 | 0.803 | 0.813 | 0.202 | 0.383 |
| List.get_Item | 24.211 | 6.919 | 7.096 | 7.064 | 6.580 | 0.477 | 1.220 |
| Nullable.HasValue | 17.253 | 1.254 | 0.843 | 0.841 | 0.850 | 0.427 | 0.427 |
| Nullable.GetValueOrDefault | 16.978 | 1.216 | 0.823 | 0.816 | 0.829 | 0.191 | 0.337 |
| Memory.Length | 19.221 | 1.216 | 0.834 | 0.848 | 0.867 | 0.276 | 0.476 |
| KeyValuePair.Value | 16.530 | 1.208 | 0.836 | 0.832 | 0.828 | 0.197 | 0.334 |

### Clang 21.0.0，clang-cl /clang:-O3，LLD 23.1.5

| 方法 | A 桥 | B 直调 | C LTO | D inline | E 强制 | F 手写 | G 根对照 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| List.Count | 13.630 | 1.008 | 0.616 | 0.626 | 0.613 | 0.198 | 0.200 |
| List.get_Item | 17.111 | 3.100 | 3.010 | 2.018 | 1.873 | 0.442 | 0.916 |
| Nullable.HasValue | 14.641 | 1.518 | 0.621 | 0.612 | 0.606 | 0.179 | 0.179 |
| Nullable.GetValueOrDefault | 13.674 | 1.025 | 0.604 | 0.603 | 0.615 | 0.238 | 0.232 |
| Memory.Length | 14.333 | 1.036 | 0.675 | 0.685 | 0.675 | 0.293 | 0.298 |
| KeyValuePair.Value | 13.286 | 1.026 | 0.607 | 0.606 | 0.606 | 0.228 | 0.235 |

五个简单访问器分别计算中位耗时比，再取几何平均。各行独立比较。

| 比较 | MSVC 加速比 | Clang 加速比 | 结论 |
| --- | ---: | ---: | --- |
| A / B | 14.15× | 12.55× | 优先消除桥接和解释执行 |
| B / D | 1.47× | 1.77× | 让编译器看到定义有额外收益 |
| D / E | 0.99× | 1.01× | 默认用普通 inline 即可 |
| E / G | 2.16× | 2.76× | 无需 GC 根快照的调用点值得单独识别 |

## 从最终 EXE 看成本

按链接 map 定位六个调用者，使用 llvm-objdump 反汇编。分析的是第二个求和循环，初始化容器的构造桥不计入。两个编译器在 B 中均保留六个直调，在 C/D/E 中都消除了五个简单访问器的调用。只有 Item 存在内联决策差异。

### List.Count

以下是主循环静态指令条数与每趟处理的元素数，包括回跳，不含被调用者、慢路径和尾循环。

| 组 | MSVC 指令 / 元素 | Clang 指令 / 元素 |
| --- | ---: | ---: |
| A | 24 / 1 | 21 / 1 |
| B | 23 / 1 | 20 / 1 |
| C、D、E | 18 / 1 | 15 / 1 |
| F | 11 / 2 | 20 / 4 |
| G | 7 / 1 | 20 / 4 |

MSVC 的 B 组保留方法上下文加载、调用、结果状态检查和栈上返回槽读取。以下片段省略地址并缩短符号名。

```asm
mov  r8, qword ptr [rip + 0x1132de]
mov  rdx, qword ptr [rsp + 0x38]
lea  rcx, [rbp - 8]
call List_get_Count
cmp  byte ptr [rbp - 4], sil
je   error
add  edi, dword ptr [rbp - 8]
```

Clang D 组主循环中，字段值直接加到累加器。目标方法的上下文加载、调用和结果检查已经消失，但仍在重置根计数、初始化槽、写入对象、递增计数。MSVC 同样保留这些写入。

```asm
mov  ecx, edi
and  ecx, 0x3f
mov  rdx, qword ptr [rbp + 0x10]
mov  rcx, qword ptr [rdx + 8*rcx + 0x20]
mov  qword ptr [rbp], 0
mov  rdx, qword ptr [rbp - 0x20]
mov  qword ptr [rdx], 0
mov  rdx, qword ptr [rbp - 0x20]
mov  r8, qword ptr [rbp]
mov  qword ptr [rdx + 8*r8], rcx
inc  qword ptr [rbp]
add  r9d, dword ptr [rcx + 0x18]
inc  edi
dec  ebx
jne  loop
```

[调用指令生成](../../src/leanaot/LeanAOT.ToCpp/MethodWriterBase.cs#L3405)在最终选择调用形式前就执行了 [WriteRootSnapshot](../../src/leanaot/LeanAOT.ToCpp/MethodWriterBase.GcRoots.cs#L22)。[AotRootScope.assign](../../src/runtime/codegen/leanclr_common.h#L461) 将求值栈里的引用或地址复制到 GC 可见的缓冲区。内联并不会自动消除这些存储。

G 组让 Clang 的 Count 主循环与 F 一样四路展开。MSVC G 的主循环只剩下七条指令，但 F 展开两路，使用了两个累加器。内联后 MSVC 仍未完全达到手写吞吐量，不能将剩下的差距归因于调用协议。

```asm
lea  ecx, [rax + rdx]
and  ecx, 0x3f
mov  rcx, qword ptr [r8 + 8*rcx + 0x20]
add  esi, dword ptr [rcx + 0x18]
inc  edx
cmp  edx, r13d
jl   loop
```

### List.get_Item

| 组 | MSVC 热路径 | Clang 热路径 |
| --- | --- | --- |
| B、C | 调用 get_Item | 调用 get_Item |
| D | 调用私有 get_Item | 已内联 |
| E | 已内联 | 已内联 |
| F | 仅越界调用原方法 | 仅越界调用原方法 |
| G | 已内联，越界才建立内部根作用域 | 已内联，越界才建立内部根作用域 |

索引器包含一个越界时调用 ThrowHelper 的分支。E 组即使总是访问合法索引，每次仍会执行调用方根快照、检查泛型元数据是否已经初始化、保存并链接被调用方的根作用域，读完元素再恢复作用域。元数据解析函数只在首次初始化时执行。MSVC 在正常返回时还保留了状态字节写入和测试。

MSVC E 的关键顺序如下，省略了部分指令。可以看到根作用域的写入早于逻辑长度检查。

```asm
cmp  byte ptr [rip + 0x1129bf], 0
jne  initialized
; resolve_generic_metadata_tokens
initialized:
; set up AotRootScope
mov  qword ptr [rip + 0x115997], rcx
cmp  edi, dword ptr [rax + 0x18]
jb   valid
; ThrowHelper bridge
valid:
mov  rax, qword ptr [rax + 0x10]
mov  ecx, dword ptr [rax + 4*rdi + 0x20]
mov  dl, 1
mov  eax, ecx
mov  dword ptr [rsp + 0x68], ecx
mov  qword ptr [rip + 0x115930], r8
test dl, dl
je   error
```

G 只将内部作用域的建立与恢复移到越界分支。MSVC 从 6.580 降至 1.220 ns，Clang 从 1.873 降至 0.916 ns，分别加速 5.39× 和 2.04×。F 仍快于 G，F 同时移走了正常路径上的调用者快照、元数据检查和异常返回处理，无法根据这个差值单独估计每一项成本。

## 实施建议

1. 优先让未配置 CoreLib AOT 的小方法按需生成可见的 C++ 定义。第一版只考虑可确定目标的简单叶子方法，保留版本依赖校验、显式排除、泛型共享约束和原有回退。利用已有方法生成流程，按需引入定义并去重，控制额外方法数、编译时间及峰值内存。普通 inline 足以覆盖本轮五个简单访问器。
2. 同步引入保守的“此调用点不会触发 GC”判定。先对完整生成路径证明没有分配、运行时调用、类型初始化、元数据解析、异常移交及可能进入运行时的诊断钩子，再跳过该点的快照。仅凭方法短、带 inline 或无托管调用均不充分。检查前一快照残留及下一安全点的覆盖，避免延长对象寿命。验证 GC 压力下引用、内部指针、含引用结构体及异常分支的存活性。
3. 对索引器这类带 ThrowHelper 的小方法，优先把只服务于慢路径的根作用域、异常辅助方法元数据解析下沉。保留无符号范围检查、原始异常类型和调用点语义，再测是否需要强制内联。仅在能够保留所有异常、根与诊断行为时推广。
4. 暂缓通用 IL 内联及自行实现常量传播、死代码消除。MSVC 的展开差异可再用真实业务循环验证，不宜据此引入通用循环优化。

## 测量边界和复现

- Win64，i5-13600KF，固定逻辑处理器 4。生成器 Release，仓库 Mono 4.5 mscorlib，默认生成选项。运行库由对应编译器按仓库 CMake Release 构建，标记清扫 GC，GC Debug 和诊断关闭。Clang 来自 NDK r29，目标 x86_64-pc-windows-msvc。编译选项表头适用于基准和生成代码，两套链接均禁用 ICF。
- 复用 il-families 宿主。每次在新进程中先调用 1 次再预热 3 次，分别使用 1 和 16,384 次迭代，随后计时一次。每轮随机打乱 84 个组合。A 每样本 8,388,608 次，B 至 G 每样本 33,554,432 次。计时包含一次宿主调用、64 个元素的构造和返回结果封装。G 和 F 的比较也包含编译器展开、布局等连带影响。
- 所有泛型实参均为 int。运行时以种子和索引构造变化的值，循环读取 64 项，Nullable 混合有值与无值，Item 轮换访问 0 至 3。HasValue 用条件表达式转成 0/1。每组另用种子 29、137 次迭代验证非整周期，正式测量用种子 7。逐次对独立计算的校验和、AOT 入口及计时内 GC 次数做断言。此实验不覆盖空引用、越界执行、GC 压力、共享引用类型或开启诊断的语义验证。
- 在 VS 2022 x64 开发者命令行中运行，要求 Python 3.10+、Ninja、CMake、.NET SDK、Framework64 csc、clang-cl、llvm-objdump 和兼容的 lld-link。可用环境变量 `LLD_LINK` 指定链接器路径，`P0_CPU` 指定逻辑处理器。使用空输出目录。

```powershell
$env:P0_OUT = "$PWD/out/inline-p0-repro"
python scripts/benchmarks/inline_p0.py
python scripts/benchmarks/inline_p0.py --summary
```

[脚本](../../scripts/benchmarks/inline_p0.py)保留 Methods.cs、选择规则、各组生成物、链接 map、按调用者拆分的 .asm、samples.jsonl 及 timings.csv。使用 `--reuse` 可复测已有二进制并覆盖该目录的采样。生成代码的实验变换仅针对本分支当前输出格式。
