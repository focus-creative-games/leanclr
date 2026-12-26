# LeanCLR Profiler 与诊断使用指南（D0～D2）

本文对应 `coreclr-full`。链接中的性能数据来自 `mono-minimal`。参阅[总体设计](profiler-and-diagnostics-design.md)、[Win64 实测](performance/diagnostics-win64.md)和[公开 C 接口](../src/runtime/public/diagnostics.h)。同一时刻仅允许一个会话。只跟踪启动会话的线程，其他线程的探针不会写入此会话。分配增量按当前线程统计，GC 次数和堆大小是运行时全局值。启动线程退出前必须停止并释放会话。所有操作都在运行时所属线程上执行，不能从异步信号或其他线程调用。

## 选择构建

使用 .NET 10 的 `System.Private.CoreLib.dll`，CMake 配置加上 `-DLEANCLR_BCL_ADAPTER=CORECLR_NET10` 和 `-DLEANCLR_EXECUTION_PROFILE=FULL`。LeanAOT 加上 `--leanaot-runtime-api-profile coreclr-net10`。基准脚本从环境变量 `LEANCLR_NET10_RUNTIME_DIR` 指定的目录或 `out/net10-runtime-win-x64/runtimes/win-x64/lib/net10.0` 读取运行时 DLL。

| CMake | LeanAOT 参数 | 可开启的最高会话模式 | 用途 |
|---|---|---|---|
| `-DLEANCLR_DIAGNOSTICS=OFF`（默认） | `--leanaot-diagnostics off`（默认） | 无 | 发布版本，保留 C 接口桩 |
| `-DLEANCLR_DIAGNOSTICS=BASIC` | `off` | COUNTERS | 计数快照、帧与用户标记，无方法探针 |
| BASIC 再加 `-DLEANCLR_BASIC_STACK=ON` | `stack` | STACK | 混合栈、调用次数、错误、移交 |
| `-DLEANCLR_DIAGNOSTICS=FULL` | `full` | INSTRUMENT | 方法计时、累计分配归因、AOT 调用点 |

运行时支持较低级别的 AOT 代码。生成的 C++ 与运行时应使用相同编译定义，链接 CMake 的 leanclr 目标会继承定义。非 CMake 宿主使用 `LEANCLR_DIAGNOSTICS=0/1/2` 和 `LEANCLR_BASIC_STACK=0/1`。PGO 保持独立。

- `leanclr_diag_get_capabilities()` 返回最高会话模式 0～3。实际覆盖还取决于 AOT 生成选项。可用 `--leanaot-diagnostics-filter "::MyMethod"` 按 `程序集!完整签名` 区分大小写的子串筛选。
- `generic-aot-report.json` 的 `diagnostics` 节给出 bodies、omitted、coverage、sites 和筛选条件。coverage 是有探针的生成方法体占全部生成方法体的比例，无方法体时为 null。共享体计一次。解释回退和动态调用次数另计。
- 未插桩的 AOT 方法不会在栈中产生独立节点。其子调用连接到可见祖先，耗时可能归入该祖先。解释器通过 invoker 调用的原生桥可记为 bridge，AOT 内部直接调用的原生辅助函数一般归入调用者。分析时需保留同一构建的生成报告。

### AOT 空闲开销与代码大小

`stack` 和 `full` 默认在适合的小方法入口检查一次是否正在采集方法。未启动或仅开 COUNTERS 时走无方法探针的实现，采集时走保留方法栈的实现。每个子调用独立选择，因此无需修改方法指针，也无需重启运行时切换会话。编译后实际代码大小受内联影响。

- `generic-aot-report.json` 的 `diagnostics.split_bodies` 表示使用两条路径的生成体数，它们共用一个方法体 ID，计入覆盖率一次。
- 若更看重代码大小，可加 `--leanaot-diagnostics-compact`。该选项保留单份实现和运行时检查，采集能力与过滤规则不变。
- 融合掉的空 `System.Object::.ctor` 调用不生成子调用点。托管派生类自己的构造函数仍正常计数。异常处理、间接调用缓存等复杂方法保留单份实现。

详见[优化后实测和机器码分析](performance/diagnostics-aot-win64.md)。

## 从 C 宿主采集

下例假设运行时已经初始化，宿主已打开二进制输出文件。生产环境应在每帧结束后按预算调用 read，并按返回次序保存各页。文件写入或其他宿主工作移到方法探针之外。

```c
#include "public/diagnostics.h"
#include <stdio.h>

int capture(FILE* file, void (*run_frame)(void))
{
    LeanclrDiagConfig cfg = {0};
    cfg.size = sizeof(cfg);
    cfg.version = LEANCLR_DIAG_VERSION;
    cfg.mode = LEANCLR_DIAG_INSTRUMENT;
    cfg.flags = LEANCLR_DIAG_EVENTS;
    cfg.max_records = 16384;
    uint32_t id;
    int rc = leanclr_diag_start(&cfg, &id);
    if (rc != LEANCLR_DIAG_OK) {
        run_frame();
        return rc;
    }
    leanclr_diag_begin_frame(id, 1);
    run_frame();
    leanclr_diag_end_frame(id, 1);
    rc = leanclr_diag_stop(id);
    if (rc == LEANCLR_DIAG_OK) {
        LeanclrDiagPage page;
        while ((rc = leanclr_diag_read(id, &page)) == LEANCLR_DIAG_OK) {
            size_t n = sizeof(page.header) + page.header.count * sizeof(page.records[0]);
            if (fwrite(&page, 1, n, file) != n) {
                rc = -1;
                break;
            }
        }
        if (rc == LEANCLR_DIAG_EMPTY) rc = LEANCLR_DIAG_OK;
    }
    leanclr_diag_release(id);
    return rc;
}
```

1. 宿主零初始化配置，填写 size、version、mode。COUNTERS 不接受 EVENTS。STACK 与 INSTRUMENT 可选 EVENTS，增记方法进退时间线。计数模式也可记录帧和用户区间。
2. 用 `register_marker` 预注册最多 55 字节的非空名称，缓存返回 ID，用 `begin/end` 成对记录区间。区间后进先出，帧不可嵌套。各会话独立注册。注册满、名称过长或事件页已满会返回 LIMIT。
3. `get_counters` 读取会话累计量和瞬时堆状态。STACK 及以上用 `get_stack` 读取当前可见栈，从根到叶。先用空指针和 0 查询深度。若缓冲不足则返回 LIMIT，若深度超出采集上限，即使缓冲足够也只能取得保留的前缀。
4. `stop` 在同一时间戳结算未退出的调用并标记 partial。运行时 shutdown 会停止会话。先读完再 release，release 会丢弃未读取数据。会话占用期间再次启动返回 BUSY，旧会话 ID 无效。
5. `read` 每次最多取 32 条记录。运行中 EMPTY 表示暂时无数据，停止后还要继续读，直到符号、聚合与结尾都读完。v1 是小端格式，每页 40 字节头加 count 条 72 字节记录。不要写出整页的空闲尾部。

## 容量和计量

| 参数 | 默认 | 硬上限 |
|---|---:|---:|
| max_depth（方法栈、标记嵌套各自计数） | 256 | 65,536 |
| max_nodes（调用路径节点） | COUNTERS 0，STACK 512，INSTRUMENT 4,096 | 262,144 |
| max_records（环形缓冲） | 256 | 1,048,576 |
| max_markers | 32 | 65,536 |

启动时一次性申请原生内存。0 选择默认值。申请失败返回 OOM，不接管执行。缓冲满时保留旧事件并累计 dropped，节点容量或散列表探测耗尽时累计 unknown，深度超限时累计 truncated。聚合与事件容量独立。超深调用的时间可能包含在最后一个可见祖先的自身时间中。出现丢失时不能把进退事件视作完整时间线。

- 会话计时采用宿主单调时钟，回拨时钳制并记录 clock_errors。STACK 不计算方法耗时和分配。INSTRUMENT 的 inclusive 包含子调用，self 扣除直接子调用。采集本身的开销会影响这些值。
- allocated 为成功托管分配累计字节增量，包含对齐。heap_used 和 heap_size 是读取时的堆用量与容量。session_bytes 是诊断会话申请的原生字节，不含分配器内部开销、宿主文件缓存或程序代码。
- AOT 异常移交解释器保持同一逻辑调用。节点 backend 表示入口，handoffs 和 resumed_ns 标明移交次数和恢复后的时间。errors 统计以错误退出的调用，异常在方法体内被捕获且正常返回时不计为该方法失败。
- 节点按父路径、调用点、后端、实际方法与生成体区分。JSON 中 caller_offset 在解释器侧为 IR 字节偏移，在 FULL AOT 侧为 IL 字节偏移，缺失时为 null。符号带 MVID、token 和泛型参数，body 为生成批次内编号。名称超过 511 字节会截断并标记 clipped。不可用的类型显示为问号。

## 离线读取

```powershell
out/diag/FULL/Release/il-aot.exe out/diag/managed DiagMixed 7 19 events out/diag/mixed.lctrace
python src/tools/leandiag/leandiag.py out/diag/mixed.lctrace tree
python src/tools/leandiag/leandiag.py out/diag/mixed.lctrace top
python src/tools/leandiag/leandiag.py out/diag/mixed.lctrace json --events
```

示例的树是 DiagMixed（AOT，1 次）→ DiagBridge（解释器，7 次）→ DiagLeaf（AOT，7 次）。top 按自身耗时、调用次数降序排列，递归方法的 inclusive 可能重复包含子调用。summary 只显示总量。读取器检查页序、版本、校验和、结尾与调用守恒，默认不保存逐条事件，显式展示上限为一百万条。

本阶段覆盖 D0～D2。采样、详细 GC 分阶段事件、异常现场、远程流式诊断和堆快照不在此版本内。
