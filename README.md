# LeanCLR

语言: [中文](./README.md) | [English](./README_EN.md)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?logo=github)](https://github.com/focus-creative-games/leanclr) [![Gitee](https://img.shields.io/badge/Gitee-Repository-C71D23?logo=gitee)](https://gitee.com/focus-creative-games/leanclr)

[![license](https://img.shields.io/badge/license-MIT-blue.svg)](https://github.com/focus-creative-games/leanclr/blob/mono-minimal/LICENSE) [![Ask DeepWiki](https://img.shields.io/badge/Ask-DeepWiki-0A66C2?style=flat)](https://deepwiki.com/focus-creative-games/leanclr) [![Discord](https://img.shields.io/badge/Discord-Join-7289DA?logo=discord&logoColor=white)](https://discord.gg/esAYcM6RDQ)

LeanCLR 是一个用 C++17 实现的轻量级 CLR，适合在游戏、应用和嵌入式设备中运行 C#。它支持直接解释执行 IL，也可以用 LeanAOT 将选定的方法编译为 C++，其余方法交给解释器执行。两种方式可以混用，无需 JIT。

## 版本与分支

先根据程序集依赖选择基础类库（BCL），再根据线程和平台服务需求选择运行时。依赖 `mscorlib` 的项目选 Mono，面向 `net10.0`、使用 `System.Private.CoreLib` 的项目选 .NET 10。四个分支都使用 LeanCLR 自己的虚拟机。

| 分支 | BCL | 执行与 GC | 适用场景 |
|---|---|---|---|
| [`mono-minimal`](https://github.com/focus-creative-games/leanclr/tree/mono-minimal) | Mono | 单线程、全量 GC | 嵌入现有 Mono 逻辑，或由宿主提供平台服务 |
| [`mono-full`](https://github.com/focus-creative-games/leanclr/tree/mono-full) | Mono | 多线程、全量及增量 GC | 需要线程同步、文件、压缩、DNS、Socket 或 HTTP 的应用 |
| [`coreclr-minimal`](https://github.com/focus-creative-games/leanclr/tree/coreclr-minimal) | .NET 10 | 单线程、全量 GC | 运行以计算和数据处理为主的 `net10.0` 程序集，包括 Wasm 目标 |
| [`coreclr-full`](https://github.com/focus-creative-games/leanclr/tree/coreclr-full) | .NET 10 | 多线程、全量及增量 GC | 需要线程池、异步 I/O、网络、密码学或区域设置的原生应用 |

**Minimal** 适合由宿主控制调度的场景。**Full** 支持解释器与 LeanAOT 在共享托管堆上并行执行，线程通过安全点配合 GC。Full 的 BCL 覆盖范围取决于平台和原生依赖，使用前请核对所需 API。

## 运行时能力与验证范围

- **托管代码** 支持泛型、值类型、数组、委托、反射和异常处理。LeanAOT 可直接调用已绑定的 intrinsic 和 icall，支持的异常处理方法在正常路径执行 AOT 代码，抛出异常后由解释器接管。
- **原生互操作** 支持注册 P/Invoke 以及用 LeanAOT 生成包装函数。仓库提供公共宿主 API、`leanrun` 和 [standalone 启动示例](src/samples/startup/README.md)。
- **平台** 运行时要求小端字节序。两个 Full 分支的原生 CI 覆盖 Windows x64、Linux x64 和 Linux ARM64。WebAssembly 使用单线程 Minimal 配置。macOS、Android、iOS、HarmonyOS 等移植目标需要按宿主单独验证。
- **兼容性** Mono Full 的 BTLS 支持需要额外的原生库。CoreCLR Full 的网络测试覆盖 HTTP/1.1 和 HTTPS 客户端，暂未覆盖 HTTP/2、HTTP/3、TLS 服务端和客户端证书认证。

查看 [Mono Full 并行执行](https://github.com/focus-creative-games/leanclr/blob/mono-full/docs/mono-full-execution.md)、[.NET 10 Minimal 支持范围](https://github.com/focus-creative-games/leanclr/blob/coreclr-minimal/docs/coreclr-net10-development-status.md)、[.NET 10 Full 平台能力与依赖](https://github.com/focus-creative-games/leanclr/blob/coreclr-full/docs/coreclr-full-f0.md) 和 [各分支 CI 结果](https://github.com/focus-creative-games/leanclr/actions)。

## 构建运行时

切换到目标分支后，从仓库根目录执行下表中的配置命令。每个配置使用独立的构建目录，避免复用其他分支的 CMake 缓存。

| 分支 | CMake 配置命令 |
|---|---|
| `mono-minimal` | `cmake -S src/runtime -B out/mono-minimal -DCMAKE_BUILD_TYPE=Release -DLEANCLR_HOST=PORTABLE` |
| `mono-full` | `cmake -S src/runtime -B out/mono-full -DCMAKE_BUILD_TYPE=Release -DLEANCLR_HOST=NATIVE` |
| `coreclr-minimal` | `cmake -S src/runtime -B out/coreclr-minimal -DCMAKE_BUILD_TYPE=Release -DLEANCLR_BCL_ADAPTER=CORECLR_NET10` |
| `coreclr-full` | `cmake -S src/runtime -B out/coreclr-full -DCMAKE_BUILD_TYPE=Release -DLEANCLR_BCL_ADAPTER=CORECLR_NET10 -DLEANCLR_HOST=NATIVE -DLEANCLR_EXECUTION_PROFILE=FULL` |

例如，在 `mono-minimal` 上完成配置后运行 `cmake --build out/mono-minimal --config Release --target leanclr`。其他分支将构建目录替换为表中对应路径。

`LEANCLR_HOST` 选择平台服务来源（`PORTABLE`、`NATIVE` 或 `CUSTOM`）。两个 CoreCLR 分支都需要显式选择 `CORECLR_NET10`。`coreclr-full` 默认使用 `MINIMAL` 执行配置，启用 `FULL` 需要原生宿主。LeanAOT 对应的 .NET 10 参数为 `--leanaot-runtime-api-profile coreclr-net10`。

## 文档

完整文档站点：**https://doc.leanclr.com**

- [快速开始](https://doc.leanclr.com/docs/getting-started/overview)
- [构建与集成](https://doc.leanclr.com/docs/integration/overview)
- [AOT](https://doc.leanclr.com/docs/aot/overview)
- [互操作](https://doc.leanclr.com/docs/interop/overview)
- [测试指南](https://doc.leanclr.com/docs/development/testing)
- [贡献指南](https://doc.leanclr.com/docs/development/contributing)
- [架构与分支维护](docs/architecture.md) · [运行时分层](src/runtime/bcl/README.md) · [内存所有权](src/runtime/alloc/README.md)

## 引擎宿主仓库

Unity、Godot 和 Unreal Engine 的宿主适配由独立仓库维护，通过 LeanCLR 公共 API 接入。

| 引擎 | 仓库 | 集成目标 |
|------|------|----------|
| Unity / 团结引擎 | [leanclr-unity](https://github.com/focus-creative-games/leanclr-unity) | Unity 宿主适配及构建发布集成 |
| Godot | [leanclr-godot](https://github.com/focus-creative-games/leanclr-godot) | Godot 宿主、对象与资源适配 |
| Unreal Engine | [leanclr-ue](https://github.com/focus-creative-games/leanclr-ue) | UE 插件、模块及构建发布集成 |

## 联系方式

- 邮箱：leanclr#code-philosophy.com
- Discord 频道：<https://discord.gg/esAYcM6RDQ>
- QQ 群：1047250380
