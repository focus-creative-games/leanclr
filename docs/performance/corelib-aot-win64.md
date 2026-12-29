# Win64 无筛选 CoreLib AOT 验证

## 验证范围

在 Windows x64 使用 MSVC 2022 Release、C++17。Mono 输入仓库的 `mono-4.5/mscorlib.dll`，CoreCLR 输入 .NET 10.0.8 win-x64 的 `System.Private.CoreLib.dll`。每次将一个完整核心库显式传给 LeanAOT，未指定 XML、PGO 方法白名单或其他方法筛选。使用默认泛型和签名扫描预算，以及常规 Windows P/Invoke 配置。编译时使用 `/bigobj` 支持大型翻译单元。

| 分支 | 生成并编译的 C++ 文件 | 泛型方法体 | 普通方法回退记录 | 泛型回退记录 | 独立直接调用探针 |
| --- | ---: | ---: | ---: | ---: | ---: |
| mono-minimal | 44 | 2,048 | 712 | 1,311 | 15 |
| mono-full | 44 | 2,048 | 712 | 1,311 | 71 |
| coreclr-minimal | 47 | 2,048 | 1,268 | 3,222 | 228 |
| coreclr-full | 48 | 2,048 | 1,270 | 3,222 | 231 |

四个分支全部通过。逐分支核对对象文件，排除测试入口自身后共 183 个，与生成文件数一致。四个测试程序均完成链接并通过原生 ABI 检查。另有 545 个直接调用点通过代码检查，解释器与 AOT 对照、每分支 42 项 native calli 专项测试和 .NET 10 对照也通过。

计数取自新生成目录、`generic-aot-report.json` 和直接调用检查日志。回退记录不等于唯一方法数。泛型回退中，Mono 每分支 1,039 条、CoreCLR 每分支 1,818 条由默认的 2,048 实例预算触发。其余包括异常处理限制、不可用的方法体和运行时绑定。Mono 另有 3 个 vararg 方法由生成器跳过。无筛选指输入范围，不能据此认定已消除解释执行或验证了所有库函数的运行时行为。

## 发现与修复

- Mono 的 `String.GetHashCode`、`RuntimeType.GetGenericArgumentsInternal` 和 `Environment.FailFast` 仅用短名绑定，将不同参数列表的托管重载误配给同一原生函数。运行时注册表和 LeanAOT 一起改用完整签名。保留原生函数的参数数量检查，其他重载沿用自己的 IL。
- CoreCLR 生成字符串构造时固定引用 Mono 头文件，同一翻译单元可能定义两次 `SystemString`。现在按当前运行时配置查找构造函数头文件。
- `ldobj` 原先把存储类型当作求值栈变量类型。展开泛型字典时，调用方尝试把具体引用直接传入接收 `RtObject*` 的桥。现在先按实际存储类型读取，再转换成求值栈类型，保留小整数的正确读取宽度。
- CoreCLR 的 `TypedReference` 在求值栈和生成的字段布局中使用不同的 C++ 类型。读取按值传递的实例字段时复用带编译期大小及可复制性检查的布局转换。

## 复现

在对应的分支根目录运行一条命令。CoreCLR 示例使用本地 .NET 10 运行时，目录需包含 `System.Private.CoreLib.dll`。

```powershell
# mono-minimal 或 mono-full
python scripts/test/direct-calls.py --whole-corelib

# coreclr-minimal
python scripts/test/direct-calls.py --whole-corelib --runtime out/net10-runtime-win-x64/runtimes/win-x64/lib/net10.0

# coreclr-full
python scripts/test/direct-calls.py --whole-corelib --full --runtime out/net10-runtime-win-x64/runtimes/win-x64/lib/net10.0
```

脚本使用新的临时输出目录，检查关键方法和绑定，编译全部生成的翻译单元并链接 `corelib-wrappers.exe`。该程序测试原生参数和结果传递。独立的调用探针负责验证直接调用目标，另有解释器和 AOT 入口对照。未指定 `--whole-corelib` 时沿用原有筛选场景。native calli 专项测试另用 `src/tests/calli/verify-native.ps1` 运行。

两个 full 分支首次编译时源盘空间不足，改用 C 盘独立的干净构建目录后通过。可用 `--build-root <目录>` 指定其他磁盘上的分支专用目录，同时将 `TEMP` 和 `TMP` 指向有足够空间的临时目录。
