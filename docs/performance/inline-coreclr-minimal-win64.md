# coreclr-minimal 的 LeanAOT 内联验证（Win64）

本分支使用 .NET 10 Win64 的 System.Private.CoreLib。使用 CoreCLR 的类型布局和 .NET 10 的 ThrowArgumentOutOfRange_IndexMustBeLessException 匹配 List 索引器。

## P1～P5 正式版

六项加速比的几何平均值如下。两种情况都比较同一版生成器关闭和打开内联的结果。A、X 仅选业务程序集，B、Y 额外选择六个 CoreLib 方法。结果反映热循环中的访问器吞吐量，无法直接外推到应用整体。

| 编译器 | 未选择 CoreLib 方法 A/X | 已选择 CoreLib 方法 B/Y |
| --- | ---: | ---: |
| MSVC | 42.34× | 3.29× |
| Clang | 59.87× | 4.62× |

每格取 11 轮中位数，单位为 ns/元素，越小越好。[全部采样](data/inline-calls-coreclr-minimal-win64.csv)包含各轮耗时、迭代数和校验值。

| 编译器 | 方法 | A 关 | X 开 | A/X | B 关 | Y 开 | B/Y |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| MSVC | List.Count | 19.575 | 0.411 | 47.68× | 1.200 | 0.411 | 2.92× |
| MSVC | List.get_Item | 27.774 | 0.485 | 57.27× | 6.765 | 0.483 | 14.01× |
| MSVC | Nullable.HasValue | 18.979 | 0.589 | 32.22× | 1.276 | 0.593 | 2.15× |
| MSVC | Nullable.GetValueOrDefault | 19.644 | 0.504 | 38.98× | 1.194 | 0.510 | 2.34× |
| MSVC | Memory.Length | 19.220 | 0.446 | 43.10× | 1.196 | 0.446 | 2.68× |
| MSVC | KeyValuePair.Value | 19.619 | 0.504 | 38.95× | 1.155 | 0.505 | 2.29× |
| Clang | List.Count | 15.300 | 0.320 | 47.77× | 1.005 | 0.322 | 3.13× |
| Clang | List.get_Item | 18.010 | 0.480 | 37.52× | 2.986 | 0.482 | 6.19× |
| Clang | Nullable.HasValue | 15.066 | 0.174 | 86.55× | 1.006 | 0.177 | 5.68× |
| Clang | Nullable.GetValueOrDefault | 15.363 | 0.229 | 67.16× | 1.016 | 0.229 | 4.43× |
| Clang | Memory.Length | 15.498 | 0.235 | 66.08× | 1.034 | 0.232 | 4.46× |
| Clang | KeyValuePair.Value | 15.299 | 0.229 | 66.92× | 1.019 | 0.228 | 4.46× |

对比两套编译器的反汇编，B 中六个调用者均直接调用对应的 CoreLib 方法。Y 中五个简单访问器的直接调用消失，List.get_Item 仍保留越界时的原方法调用。

## P0 内联对照

复用正式版的 A、B 二进制并单独随机排序计时。C 启用跨单元优化，D、E 分别使用同单元 inline 和强制内联，F 采用针对用例的手写路径，G 在 E 上调整根快照位置。F 仅用于测试合法输入。详见[实验设计](inline-p0-win64.md)和[本分支采样](data/inline-p0-coreclr-minimal-win64.csv)。下表单位同为 ns/元素。

| 编译器 | 方法 | A | B | C | D | E | F | G |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| MSVC | List.Count | 19.970 | 1.207 | 0.805 | 0.815 | 0.809 | 0.201 | 0.379 |
| MSVC | List.get_Item | 27.732 | 6.874 | 6.927 | 6.831 | 6.509 | 0.456 | 1.214 |
| MSVC | Nullable.HasValue | 19.471 | 1.289 | 0.821 | 0.836 | 0.829 | 0.318 | 0.426 |
| MSVC | Nullable.GetValueOrDefault | 19.955 | 1.156 | 0.834 | 0.826 | 0.815 | 0.192 | 0.332 |
| MSVC | Memory.Length | 19.390 | 1.220 | 0.823 | 0.811 | 0.819 | 0.255 | 0.409 |
| MSVC | KeyValuePair.Value | 20.195 | 1.191 | 0.813 | 0.853 | 0.816 | 0.199 | 0.336 |
| Clang | List.Count | 15.744 | 1.016 | 0.604 | 0.601 | 0.604 | 0.203 | 0.199 |
| Clang | List.get_Item | 18.617 | 3.067 | 3.008 | 2.043 | 1.942 | 0.446 | 0.934 |
| Clang | Nullable.HasValue | 15.155 | 1.037 | 0.612 | 0.611 | 0.617 | 0.178 | 0.176 |
| Clang | Nullable.GetValueOrDefault | 15.621 | 1.051 | 0.603 | 0.607 | 0.612 | 0.233 | 0.234 |
| Clang | Memory.Length | 15.791 | 1.084 | 0.604 | 0.610 | 0.604 | 0.294 | 0.232 |
| Clang | KeyValuePair.Value | 15.342 | 1.023 | 0.602 | 0.609 | 0.614 | 0.234 | 0.234 |

## 验证范围与复现

- Win64 Release，i5-13600KF，固定逻辑处理器 4。MSVC 19.44 使用 /O2 /Ob2，clang-cl 21 使用 /clang:-O3。运行库与生成代码使用相同编译器。
- 每组先以 137 次迭代检查非整周期输入，再随机交错运行 11 轮，A 每轮 8,388,608 次，其余每轮 33,554,432 次。P0 共 1,008 次，正式版共 576 次，均核对 AOT 入口和校验值，计时内 GC 次数为零。
- 两种编译器各测默认配置及 CoreLib 选中、三种返回优化与引用泛型共享组合。分派、异常、intrinsic、GC 根存活均通过，四组分别触发 16,384 次回收。验证显式排除及诊断模式禁用内联。
- 无筛选生成整库 CoreLib，46 个 C++ 翻译单元通过 clang-cl /Zs 语法检查。生成器统计了 1,467 个已选内联调用点和 2,081 个泛型 intrinsic 调用点。整库检查未执行链接或逐方法运行。
- 模块协议由 3 升至 4。旧协议忽略新增尾字段，混合新旧版本、错误执行配置及 CoreLib MVID 不匹配均在初始化阶段被拒绝。新产物需配套新运行库。
- 在 VS x64 开发环境中设置好 clang-cl、llvm-objdump 和 lld-link，用不同的空目录分别设置 P0_OUT 和 P5_OUT。运行 `python scripts/benchmarks/inline_p0.py` 和 `python scripts/benchmarks/inline_calls.py`。设置 LEANCLR_NET10_RUNTIME_DIR 指向 .NET 10 Win64 运行库目录。
