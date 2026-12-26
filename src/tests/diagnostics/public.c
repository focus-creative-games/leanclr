#include "public/leanclr.h"
#include <stdio.h>

#define CHECK(cond)                                                       \
    do                                                                    \
    {                                                                     \
        if (!(cond))                                                      \
        {                                                                 \
            fprintf(stderr, "C API check failed on line %d\n", __LINE__); \
            return 1;                                                     \
        }                                                                 \
    } while (0)

int main(void)
{
    LeanclrDiagConfig config = {sizeof(LeanclrDiagConfig), LEANCLR_DIAG_VERSION, LEANCLR_DIAG_COUNTERS};
    uint32_t id = 0, marker = 0, second = 0;
    LeanclrDiagPage page;
    LeanclrDiagCounters counters;
#if LEANCLR_DIAGNOSTICS == 2
    CHECK(leanclr_diag_get_capabilities() == LEANCLR_DIAG_INSTRUMENT);
#elif LEANCLR_DIAGNOSTICS == 1 && LEANCLR_BASIC_STACK
    CHECK(leanclr_diag_get_capabilities() == LEANCLR_DIAG_STACK);
#else
    CHECK(leanclr_diag_get_capabilities() == LEANCLR_DIAGNOSTICS);
#endif
#if LEANCLR_DIAGNOSTICS == 0
    CHECK(leanclr_diag_start(&config, &id) == LEANCLR_DIAG_UNSUPPORTED);
    CHECK(leanclr_diag_read(id, &page) == LEANCLR_DIAG_UNSUPPORTED);
#else
    config.version++;
    CHECK(leanclr_diag_start(&config, &id) == LEANCLR_DIAG_INVALID);
    config.version--;
    config.max_records = UINT32_MAX;
    CHECK(leanclr_diag_start(&config, &id) == LEANCLR_DIAG_LIMIT);
    config.max_records = 8;
    config.max_markers = 2;
    CHECK(!leanclr_diag_start(&config, &id));
    CHECK(leanclr_diag_start(&config, &id) == LEANCLR_DIAG_BUSY);
    CHECK(leanclr_diag_release(id) == LEANCLR_DIAG_BUSY);
    CHECK(!leanclr_diag_begin_frame(id, 17));
    CHECK(leanclr_diag_end_frame(id, 18) == LEANCLR_DIAG_INVALID);
    CHECK(!leanclr_diag_register_marker(id, "render", &marker));
    CHECK(!leanclr_diag_register_marker(id, "render", &second) && second == marker);
    CHECK(!leanclr_diag_register_marker(id, "nested", &second));
    CHECK(leanclr_diag_register_marker(id, "extra", &second) == LEANCLR_DIAG_LIMIT);
    CHECK(!leanclr_diag_begin(id, marker));
    CHECK(!leanclr_diag_begin(id, second));
    CHECK(leanclr_diag_end(id, marker) == LEANCLR_DIAG_INVALID);
    CHECK(!leanclr_diag_end(id, second));
    CHECK(!leanclr_diag_end(id, marker));
    CHECK(!leanclr_diag_read(id, &page) && page.header.count == 8 && page.header.sequence == 0);
    CHECK(page.records[1].kind == LEANCLR_DIAG_FRAME_BEGIN && page.records[1].values[1] == 17);
    CHECK(leanclr_diag_read(id, &page) == LEANCLR_DIAG_EMPTY);
    CHECK(!leanclr_diag_end_frame(id, 17));
    CHECK(!leanclr_diag_stop(id));
    CHECK(!leanclr_diag_get_counters(id, &counters) && !counters.dropped && counters.session_bytes < 262144);
    CHECK(!leanclr_diag_read(id, &page) && page.header.sequence == 1 && page.header.count == 4);
    CHECK(leanclr_diag_stop(id) == LEANCLR_DIAG_INVALID);
    CHECK(!leanclr_diag_release(id));
    CHECK(leanclr_diag_get_counters(id, &counters) == LEANCLR_DIAG_INVALID);
#if LEANCLR_DIAGNOSTICS == 1
#if !LEANCLR_BASIC_STACK
    config.mode = LEANCLR_DIAG_STACK;
    CHECK(leanclr_diag_start(&config, &id) == LEANCLR_DIAG_UNSUPPORTED);
#endif
    config.mode = LEANCLR_DIAG_INSTRUMENT;
    CHECK(leanclr_diag_start(&config, &id) == LEANCLR_DIAG_UNSUPPORTED);
#endif
#endif
    return 0;
}
