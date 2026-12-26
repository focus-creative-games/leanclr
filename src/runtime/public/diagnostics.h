#pragma once
#include <stdint.h>
#include "export.h"
#ifndef LEANCLR_DIAGNOSTICS
#define LEANCLR_DIAGNOSTICS 0
#endif

// Owner-thread API. No callbacks from the recorder. Start with a zero-initialized
// config and set size, version and mode. Zero capacities select bounded defaults.
#ifdef __cplusplus
extern "C"
{
#endif

    enum
    {
        LEANCLR_DIAG_VERSION = 1,
        LEANCLR_DIAG_OK = 0,
        LEANCLR_DIAG_UNSUPPORTED = 1,
        LEANCLR_DIAG_INVALID = 2,
        LEANCLR_DIAG_BUSY = 3,
        LEANCLR_DIAG_LIMIT = 4,
        LEANCLR_DIAG_OOM = 5,
        LEANCLR_DIAG_EMPTY = 6
    };

    enum
    {
        LEANCLR_DIAG_COUNTERS = 1,
        LEANCLR_DIAG_STACK = 2,
        LEANCLR_DIAG_INSTRUMENT = 3
    };

    enum
    {
        LEANCLR_DIAG_EVENTS = 1
    };

    enum
    {
        LEANCLR_DIAG_INTERP = 1,
        LEANCLR_DIAG_AOT = 2,
        LEANCLR_DIAG_BRIDGE = 3
    };

    enum
    {
        LEANCLR_DIAG_START = 1,
        LEANCLR_DIAG_STOP,
        LEANCLR_DIAG_FRAME_BEGIN,
        LEANCLR_DIAG_FRAME_END,
        LEANCLR_DIAG_MARKER_NAME,
        LEANCLR_DIAG_MARKER_BEGIN,
        LEANCLR_DIAG_MARKER_END,
        LEANCLR_DIAG_ENTER,
        LEANCLR_DIAG_EXIT,
        LEANCLR_DIAG_HANDOFF,
        LEANCLR_DIAG_SYMBOL,
        LEANCLR_DIAG_NODE,
        LEANCLR_DIAG_TOTALS,
        LEANCLR_DIAG_LOSS,
        LEANCLR_DIAG_IDENTITY
    };

    enum
    {
        LEANCLR_DIAG_SUCCESS = 0,
        LEANCLR_DIAG_ERROR = 1,
        LEANCLR_DIAG_PARTIAL = 2
    };

    typedef struct LeanclrDiagConfig
    {
        uint32_t size, version, mode, flags;
        uint32_t max_depth, max_nodes, max_records, max_markers;
    } LeanclrDiagConfig;

    typedef struct LeanclrDiagCounters
    {
        uint64_t elapsed_ns, allocated_bytes, heap_used, heap_size, collections;
        uint64_t calls, completed, errors, partial, handoffs, dropped, truncated, unknown, clock_errors;
        uint32_t session_bytes, peak_records, nodes, depth, peak_depth, recording;
    } LeanclrDiagCounters;

    // Fixed-width, little-endian wire format. Read only count records after header.
    // Node values: calls, errors, incomplete, inclusive ns, self ns, inclusive B, self B.
    // Symbol values contain a NUL-terminated UTF-8 fragment. id is the node ID.
    // The last fragment has flags bit 0. flags bit 1 marks a truncated name.
    typedef struct LeanclrDiagRecord
    {
        uint16_t kind, flags;
        uint32_t id, parent, detail;
        uint64_t values[7];
    } LeanclrDiagRecord;

    typedef struct LeanclrDiagHeader
    {
        uint32_t magic, version, session, sequence, count, record_size, checksum, mode;
        uint64_t dropped;
    } LeanclrDiagHeader;

    typedef struct LeanclrDiagPage
    {
        LeanclrDiagHeader header;
        LeanclrDiagRecord records[32];
    } LeanclrDiagPage;

    typedef struct LeanclrDiagFrame
    {
        uint32_t node, backend, token, invocation;
    } LeanclrDiagFrame;

    // Highest supported mode (0 if disabled). Individual AOT bodies may have fewer probes.
    LEANCLR_API uint32_t leanclr_diag_get_capabilities(void);
    LEANCLR_API int32_t leanclr_diag_start(const LeanclrDiagConfig* config, uint32_t* session);
    LEANCLR_API int32_t leanclr_diag_get_counters(uint32_t session, LeanclrDiagCounters* counters);
    LEANCLR_API int32_t leanclr_diag_get_stack(uint32_t session, LeanclrDiagFrame* out, uint32_t capacity, uint32_t* needed);
    LEANCLR_API int32_t leanclr_diag_begin_frame(uint32_t session, uint64_t frame);
    LEANCLR_API int32_t leanclr_diag_end_frame(uint32_t session, uint64_t frame);
    LEANCLR_API int32_t leanclr_diag_register_marker(uint32_t session, const char* name, uint32_t* marker);
    LEANCLR_API int32_t leanclr_diag_begin(uint32_t session, uint32_t marker);
    LEANCLR_API int32_t leanclr_diag_end(uint32_t session, uint32_t marker);
    LEANCLR_API int32_t leanclr_diag_stop(uint32_t session);
    // May drain events while recording. Stop before reading final symbols and aggregates.
    // EMPTY means no more pages available. Release discards any unread data.
    LEANCLR_API int32_t leanclr_diag_read(uint32_t session, LeanclrDiagPage* page);
    LEANCLR_API int32_t leanclr_diag_release(uint32_t session);
#ifdef __cplusplus
}
#endif
