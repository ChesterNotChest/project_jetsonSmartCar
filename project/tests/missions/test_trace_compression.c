/*
 * 600-point trace compression test for firmware/src/mission/result_store.c.
 * Uses the real result_store public API; no copied compression algorithm.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "mission/result_store.h"

static void expected_point(uint32_t v, uint32_t *timestamp_ms, int32_t *x_mm,
                           int32_t *y_mm, int32_t *heading_mdeg)
{
    *timestamp_ms = v * 100U;
    if (v == 0U) {
        *x_mm = 0;
        *y_mm = 0;
        *heading_mdeg = 90000;
    } else {
        *x_mm = (int32_t)v;
        *y_mm = -(int32_t)v;
        *heading_mdeg = 90000 + (int32_t)v;
    }
}

static trace_record_t read_trace_at(uint32_t offset)
{
    trace_record_t page[8];
    uint32_t count = 0U;
    uint32_t total = 0U;

    memset(page, 0, sizeof(page));
    assert(result_store_read_trace_page(offset, 1U, page, &count, &total));
    assert(count == 1U);
    assert(total == result_store_trace_count());
    return page[0];
}

static void assert_record_matches(uint32_t offset, uint32_t source_index)
{
    trace_record_t rec = read_trace_at(offset);
    uint32_t ts;
    int32_t x;
    int32_t y;
    int32_t h;

    expected_point(source_index, &ts, &x, &y, &h);
    assert(rec.timestamp_ms == ts);
    assert(rec.x_mm == x);
    assert(rec.y_mm == y);
    assert(rec.heading_mdeg == h);
}

static void test_600_point_compression(void)
{
    uint32_t v;
    uint32_t version = 0U;
    trace_record_t page[8];
    uint32_t total = 0U;
    uint32_t offset;
    uint32_t prev_ts = 0U;
    bool have_prev = false;

    result_store_init();
    result_store_begin_run(9U, 4U, 0x1234U, 3U);
    assert(result_store_trace_count() == 0U);
    assert(result_store_trace_interval_ms() == 100U);
    version = result_store_version();

    for (v = 0U; v < 600U; ++v) {
        uint32_t ts;
        int32_t x;
        int32_t y;
        int32_t h;
        expected_point(v, &ts, &x, &y, &h);
        assert(result_store_append_trace(ts, x, y, h));
        assert(result_store_trace_count() <= MISSION_MAX_TRACE_POINTS);
        assert(result_store_version() != version);
        version = result_store_version();

        if (v == 256U) {
            /* First compaction: old latest (255) retained at index 127. */
            assert(result_store_trace_count() == 129U);
            assert(result_store_trace_interval_ms() == 200U);
            assert_record_matches(0U, 0U);
            assert_record_matches(127U, 255U);
            assert_record_matches(128U, 256U);
        } else if (v == 384U) {
            /* Second compaction: old latest (383) retained at index 127. */
            assert(result_store_trace_count() == 129U);
            assert(result_store_trace_interval_ms() == 400U);
            assert_record_matches(0U, 0U);
            assert_record_matches(127U, 383U);
            assert_record_matches(128U, 384U);
        } else if (v == 512U) {
            /* Third compaction: old latest (511) retained at index 127. */
            assert(result_store_trace_count() == 129U);
            assert(result_store_trace_interval_ms() == 800U);
            assert_record_matches(0U, 0U);
            assert_record_matches(127U, 511U);
            assert_record_matches(128U, 512U);
        }
    }

    /* 0..255 = 256, compaction adds 1 net point per append after 256? Exact
     * count: 129 after 512 plus 87 appended points (513..599) = 216. */
    assert(result_store_trace_count() == 216U);
    assert(result_store_trace_interval_ms() == 800U);

    /* First point, latest point before the last compression and current
     * latest point are all retained. */
    assert_record_matches(0U, 0U);
    assert_record_matches(127U, 511U);
    assert_record_matches(result_store_trace_count() - 1U, 599U);

    /* Strictly increasing timestamps and preserved source poses across the
     * whole compressed array. */
    offset = 0U;
    while (offset < result_store_trace_count()) {
        uint32_t n = 0U;
        uint32_t i;
        assert(result_store_read_trace_page(offset, 8U, page, &n, &total));
        assert(total == result_store_trace_count());
        assert(n > 0U && n <= 8U);
        for (i = 0U; i < n; ++i) {
            const trace_record_t *rec = &page[i];
            assert(rec->timestamp_ms % 100U == 0U);
            if (have_prev) {
                assert(rec->timestamp_ms > prev_ts);
            }
            prev_ts = rec->timestamp_ms;
            have_prev = true;
            assert(rec->x_mm == (int32_t)(rec->timestamp_ms / 100U));
            assert(rec->y_mm == -rec->x_mm);
            assert(rec->heading_mdeg == 90000 + rec->x_mm);
        }
        offset += n;
    }
    assert(offset == result_store_trace_count());

    /* Terminal pose update appends the final point when distinct and keeps
     * the compressed history intact; repeating it is idempotent. */
    version = result_store_version();
    assert(result_store_terminal_trace(60000U, 700, -800, 180000));
    assert(result_store_version() != version);
    assert(result_store_trace_count() == 217U);
    assert_record_matches(0U, 0U);
    assert_record_matches(127U, 511U);
    {
        trace_record_t rec =
            read_trace_at(result_store_trace_count() - 1U);
        assert(rec.timestamp_ms == 60000U);
        assert(rec.x_mm == 700 && rec.y_mm == -800 &&
               rec.heading_mdeg == 180000);
    }
    version = result_store_version();
    assert(result_store_terminal_trace(60000U, 700, -800, 180000));
    assert(result_store_trace_count() == 217U);
    assert(result_store_version() != version);
    {
        trace_record_t rec =
            read_trace_at(result_store_trace_count() - 1U);
        assert(rec.timestamp_ms == 60000U);
        assert(rec.x_mm == 700 && rec.y_mm == -800 &&
               rec.heading_mdeg == 180000);
    }
    {
        result_summary_t summary;
        assert(result_store_get_summary(&summary));
        assert(summary.trace_count == 217U);
        assert(summary.trace_interval_ms == 800U);
    }
}

int main(void)
{
    test_600_point_compression();
    puts("test_trace_compression PASS");
    return 0;
}
