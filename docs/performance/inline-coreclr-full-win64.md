# coreclr-full 的 LeanAOT 内联验证（Win64）

本分支使用 .NET 10 Win64 的 System.Private.CoreLib。使用 .NET 10 的索引异常辅助方法匹配 List 索引器。保留 FULL 的循环回边安全点、停止请求和堆访问保护。本次测试配置为 FULL，生成代码在编译为 MINIMAL 时使用协议 4。

## P1～P5 正式版

六项加速比的几何平均值如下。两种情况都比较同一版生成器关闭和打开内联的结果。A、X 仅选业务程序集，B、Y 额外选择六个 CoreLib 方法。结果反映热循环中的访问器吞吐量，无法直接外推到应用整体。

| 编译器 | 未选择 CoreLib 方法 A/X | 已选择 CoreLib 方法 B/Y |
| --- | ---: | ---: |
| MSVC | 52.51× | 3.48× |
| Clang | 43.68× | 3.21× |

每格取 11 轮中位数，单位为 ns/元素，越小越好。[全部采样](data/inline-calls-coreclr-full-win64.csv)包含各轮耗时、迭代数和校验值。

| 编译器 | 方法 | A 关 | X 开 | A/X | B 关 | Y 开 | B/Y |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| MSVC | List.Count | 23.767 | 0.406 | 58.55× | 1.199 | 0.408 | 2.94× |
| MSVC | List.get_Item | 35.038 | 0.547 | 64.00× | 7.480 | 0.551 | 13.57× |
| MSVC | Nullable.HasValue | 23.839 | 0.562 | 42.45× | 1.417 | 0.556 | 2.55× |
| MSVC | Nullable.GetValueOrDefault | 23.629 | 0.456 | 51.86× | 1.201 | 0.448 | 2.68× |
| MSVC | Memory.Length | 24.567 | 0.501 | 49.04× | 1.200 | 0.499 | 2.41× |
| MSVC | KeyValuePair.Value | 23.594 | 0.455 | 51.84× | 1.212 | 0.448 | 2.70× |
| Clang | List.Count | 18.233 | 0.414 | 44.02× | 1.098 | 0.418 | 2.63× |
| Clang | List.get_Item | 23.525 | 0.601 | 39.16× | 3.269 | 0.606 | 5.39× |
| Clang | Nullable.HasValue | 17.256 | 0.399 | 43.27× | 1.230 | 0.400 | 3.07× |
| Clang | Nullable.GetValueOrDefault | 17.729 | 0.372 | 47.68× | 1.128 | 0.372 | 3.04× |
| Clang | Memory.Length | 17.641 | 0.422 | 41.75× | 1.166 | 0.426 | 2.74× |
| Clang | KeyValuePair.Value | 17.552 | 0.375 | 46.79× | 1.135 | 0.374 | 3.03× |

对比两套编译器的反汇编，B 中六个调用者均直接调用对应的 CoreLib 方法。Y 中五个简单访问器的直接调用消失，List.get_Item 仍保留越界时的原方法调用。

## P0 内联对照

复用正式版的 A、B 二进制并单独随机排序计时。C 启用跨单元优化，D、E 分别使用同单元 inline 和强制内联，F 采用针对用例的手写路径，G 在 E 上调整根快照位置。F 仅用于测试合法输入。详见[实验设计](inline-p0-win64.md)和[本分支采样](data/inline-p0-coreclr-full-win64.csv)。下表单位同为 ns/元素。

| 编译器 | 方法 | A | B | C | D | E | F | G |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| MSVC | List.Count | 23.715 | 1.227 | 1.007 | 0.830 | 0.816 | 0.433 | 0.394 |
| MSVC | List.get_Item | 36.108 | 7.483 | 7.437 | 7.582 | 6.628 | 0.534 | 1.407 |
| MSVC | Nullable.HasValue | 23.254 | 1.427 | 1.020 | 0.902 | 0.894 | 0.527 | 0.497 |
| MSVC | Nullable.GetValueOrDefault | 23.757 | 1.230 | 0.935 | 0.808 | 0.806 | 0.378 | 0.378 |
| MSVC | Memory.Length | 24.623 | 1.217 | 0.959 | 0.826 | 0.816 | 0.480 | 0.465 |
| MSVC | KeyValuePair.Value | 24.231 | 1.210 | 0.938 | 0.821 | 0.816 | 0.380 | 0.424 |
| Clang | List.Count | 18.478 | 1.120 | 0.706 | 0.671 | 0.681 | 0.409 | 0.409 |
| Clang | List.get_Item | 23.993 | 3.334 | 3.291 | 2.444 | 2.433 | 0.578 | 1.156 |
| Clang | Nullable.HasValue | 17.281 | 1.235 | 0.750 | 0.753 | 0.754 | 0.407 | 0.404 |
| Clang | Nullable.GetValueOrDefault | 17.728 | 1.139 | 0.765 | 0.745 | 0.754 | 0.380 | 0.377 |
| Clang | Memory.Length | 17.700 | 1.198 | 0.740 | 0.740 | 0.740 | 0.480 | 0.423 |
| Clang | KeyValuePair.Value | 17.701 | 1.182 | 0.764 | 0.743 | 0.745 | 0.373 | 0.374 |

## 验证范围与复现

- Win64 Release，i5-13600KF，固定逻辑处理器 4。MSVC 19.44 使用 /O2 /Ob2，clang-cl 21 使用 /clang:-O3。运行库与生成代码使用相同编译器。
- 每组先以 137 次迭代检查非整周期输入，再随机交错运行 11 轮，A 每轮 8,388,608 次，其余每轮 33,554,432 次。P0 共 1,008 次，正式版共 576 次，均核对 AOT 入口和校验值，计时内 GC 次数为零。
- 两种编译器各测默认配置及 CoreLib 选中、三种返回优化与引用泛型共享组合。分派、异常、intrinsic、GC 根存活均通过，四组分别触发 16,384 次回收。验证显式排除及诊断模式禁用内联。
- 无筛选生成整库 CoreLib，47 个 C++ 翻译单元通过 clang-cl /Zs 语法检查。生成器统计了 1,467 个已选内联调用点和 2,081 个泛型 intrinsic 调用点。整库检查未执行链接或逐方法运行。
- 模块协议由 6 升至 7。旧协议忽略新增尾字段，混合新旧版本、错误执行配置及 CoreLib MVID 不匹配均在初始化阶段被拒绝。新产物需配套新运行库。
- 在 VS x64 开发环境中设置好 clang-cl、llvm-objdump 和 lld-link，用不同的空目录分别设置 P0_OUT 和 P5_OUT。运行 `python scripts/benchmarks/inline_p0.py` 和 `python scripts/benchmarks/inline_calls.py`。设置 LEANCLR_NET10_RUNTIME_DIR 指向 .NET 10 Win64 运行库目录。
