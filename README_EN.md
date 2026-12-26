# LeanCLR

Language: [中文](./README.md) | [English](./README_EN.md)

[![GitHub](https://img.shields.io/badge/GitHub-Repository-181717?logo=github)](https://github.com/focus-creative-games/leanclr) [![Gitee](https://img.shields.io/badge/Gitee-Repository-C71D23?logo=gitee)](https://gitee.com/focus-creative-games/leanclr)

[![license](https://img.shields.io/badge/license-MIT-blue.svg)](https://github.com/focus-creative-games/leanclr/blob/mono-minimal/LICENSE) [![Ask DeepWiki](https://img.shields.io/badge/Ask-DeepWiki-0A66C2?style=flat)](https://deepwiki.com/focus-creative-games/leanclr) [![Discord](https://img.shields.io/badge/Discord-Join-7289DA?logo=discord&logoColor=white)](https://discord.gg/esAYcM6RDQ)

LeanCLR is a lightweight CLR written in C++17 for embedding C# in games, applications and devices. Run IL directly in the interpreter or compile selected methods to C++ with LeanAOT. Both execution paths can coexist without a JIT.

## Versions and branches

Choose a base class library (BCL) to match your assemblies, then select the threading and platform services you need. Use Mono for assemblies that depend on `mscorlib` and .NET 10 for `net10.0` projects using `System.Private.CoreLib`. All four branches run on LeanCLR's own VM.

| Branch | BCL | Execution and GC | Typical use |
|---|---|---|---|
| [`mono-minimal`](https://github.com/focus-creative-games/leanclr/tree/mono-minimal) | Mono | Single thread, full GC | Embed existing Mono logic or supply platform services from the host |
| [`mono-full`](https://github.com/focus-creative-games/leanclr/tree/mono-full) | Mono | Multiple threads, full and incremental GC | Use synchronization, files, compression, DNS, sockets or HTTP |
| [`coreclr-minimal`](https://github.com/focus-creative-games/leanclr/tree/coreclr-minimal) | .NET 10 | Single thread, full GC | Run compute and data processing code targeting `net10.0`, including on Wasm |
| [`coreclr-full`](https://github.com/focus-creative-games/leanclr/tree/coreclr-full) | .NET 10 | Multiple threads, full and incremental GC | Build native applications using the thread pool, asynchronous I/O, networking, cryptography or globalization |

**Minimal** suits applications where the host controls scheduling. **Full** supports parallel interpreter and LeanAOT execution on a shared managed heap. Threads cooperate with the GC at safepoints. BCL coverage depends on the platform and native dependencies. Check the APIs you need before deployment.

## Runtime features and test coverage

- **Managed code** supports generics, value types, arrays, delegates, reflection and exceptions. LeanAOT calls mapped intrinsics and internal calls directly. For supported methods with exception handlers, normal execution stays in AOT code and the interpreter takes over on an exception.
- **Native interop** supports registered P/Invokes and LeanAOT-generated wrappers. The repository includes the public host API, `leanrun` and a [standalone startup sample](src/samples/startup/README.md).
- **Platforms** require little-endian byte order. Native CI for both Full branches covers Windows x64, Linux x64 and Linux ARM64. WebAssembly uses single-threaded Minimal. Validate macOS, Android, iOS, HarmonyOS and other targets with the intended host.
- **Compatibility** Mono Full needs a separate native library for BTLS. CoreCLR Full networking tests cover HTTP/1.1 and HTTPS clients. HTTP/2, HTTP/3, TLS servers and client certificate authentication are outside that coverage.

See [Mono Full parallel execution](https://github.com/focus-creative-games/leanclr/blob/mono-full/docs/mono-full-execution.md), [.NET 10 Minimal coverage](https://github.com/focus-creative-games/leanclr/blob/coreclr-minimal/docs/coreclr-net10-development-status.md), [.NET 10 Full platforms and dependencies](https://github.com/focus-creative-games/leanclr/blob/coreclr-full/docs/coreclr-full-f0.md) and [CI results by branch](https://github.com/focus-creative-games/leanclr/actions).

## Building the runtime

Check out the target branch and run its configuration command from the repository root. Use separate build directories to avoid reusing CMake settings across branches.

| Branch | CMake configuration command |
|---|---|
| `mono-minimal` | `cmake -S src/runtime -B out/mono-minimal -DCMAKE_BUILD_TYPE=Release -DLEANCLR_HOST=PORTABLE` |
| `mono-full` | `cmake -S src/runtime -B out/mono-full -DCMAKE_BUILD_TYPE=Release -DLEANCLR_HOST=NATIVE` |
| `coreclr-minimal` | `cmake -S src/runtime -B out/coreclr-minimal -DCMAKE_BUILD_TYPE=Release -DLEANCLR_BCL_ADAPTER=CORECLR_NET10` |
| `coreclr-full` | `cmake -S src/runtime -B out/coreclr-full -DCMAKE_BUILD_TYPE=Release -DLEANCLR_BCL_ADAPTER=CORECLR_NET10 -DLEANCLR_HOST=NATIVE -DLEANCLR_EXECUTION_PROFILE=FULL` |

For example, after configuring `mono-minimal`, run `cmake --build out/mono-minimal --config Release --target leanclr`. For other branches, substitute the corresponding build directory from the table.

`LEANCLR_HOST` selects the platform service provider (`PORTABLE`, `NATIVE` or `CUSTOM`). Select `CORECLR_NET10` explicitly on both CoreCLR branches. The `coreclr-full` branch defaults to the `MINIMAL` execution profile. Enabling `FULL` requires a native host. For .NET 10, pass `--leanaot-runtime-api-profile coreclr-net10` to LeanAOT.

## Documentation

Full documentation site: **https://doc.leanclr.com**

- [Getting Started](https://doc.leanclr.com/docs/getting-started/overview)
- [Build & Integration](https://doc.leanclr.com/docs/integration/overview)
- [AOT](https://doc.leanclr.com/docs/aot/overview)
- [Interop](https://doc.leanclr.com/docs/interop/overview)
- [Testing](https://doc.leanclr.com/docs/development/testing)
- [Contributing](https://doc.leanclr.com/docs/development/contributing)
- [Architecture](docs/architecture.md) · [Runtime layers](src/runtime/bcl/README.md) · [Memory ownership](src/runtime/alloc/README.md)

## Engine host repositories

Unity, Godot and Unreal Engine adapters use the public LeanCLR API and live in separate repositories.

| Engine | Repository | Integration target |
|------|------|------|
| Unity / Unity China | [leanclr-unity](https://github.com/focus-creative-games/leanclr-unity) | Unity hosting and build/deployment integration |
| Godot | [leanclr-godot](https://github.com/focus-creative-games/leanclr-godot) | Godot hosting, objects and resources |
| Unreal Engine | [leanclr-ue](https://github.com/focus-creative-games/leanclr-ue) | UE plugins, modules and build/deployment integration |

## Contact

- Email: leanclr#code-philosophy.com
- Discord: <https://discord.gg/esAYcM6RDQ>
- QQ Group: 1047250380
