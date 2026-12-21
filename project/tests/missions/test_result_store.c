#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "mission/result_store.h"

static sample_record_t make_sample(uint32_t run_id, uint8_t point_index,
                                  uint32_t timestamp_ms, int16_t gas_adc)
{
    sample_record_t r;
    memset(&r, 0, sizeof(r));
    r.run_id = run_id;
    r.timestamp_ms = timestamp_ms;
    r.x_mm = 100;
    r.y_mm = -200;
    r.heading_mdeg = 90000;
    r.pm_course_milli = 16900;
    r.gas_adc = gas_adc;
    r.gas_permille = (int16_t)(((int32_t)gas_adc * 1000 + 2047) / 4095);
    r.pm_adc = 100;
    r.point_index = point_index;
    r.gas_quality = (uint8_t)SAMPLE_QUALITY_OK;
    r.pm_quality = (uint8_t)SAMPLE_QUALITY_OK;
    r.flags = SAMPLE_FLAG_COURSE_UNCONFIGURED;
    return r;
}

static void test_trace_compression(void)
{
    uint32_t v;
    uint32_t version0;
    trace_record_t page[8];
    uint32_t count = 0U;
    uint32_t total = 0U;
    uint32_t end_total = 0U;
    uint32_t offset;

    result_store_init();
    result_store_begin_run(1U, 2U, 3U, 7U);
    version0 = result_store_version();
    assert(result_store_trace_count() == 0U);
    assert(result_store_trace_interval_ms() == 100U);
    for (v = 0U; v < 257U; ++v) {
        assert(result_store_append_trace(v * 100U, (int32_t)v * 3,
                                         (int32_t)v * -2, (int32_t)v));
        if (v == 256U) {
            assert(result_store_trace_count() == 129U);
            assert(result_store_trace_interval_ms() == 200U);
        }
    }
    assert(result_store_version() > version0);
    for (v = 257U; v < 384U; ++v) {
        assert(result_store_append_trace(v * 100U, (int32_t)v,
                                         (int32_t)v, (int32_t)v));
    }
    assert(result_store_trace_count() == 256U);
    assert(result_store_append_trace(384U * 100U, 384, 384, 384));
    assert(result_store_trace_count() == 129U);
    assert(result_store_trace_interval_ms() == 400U);
    for (v = 385U; v < 512U; ++v) {
        assert(result_store_append_trace(v * 100U, (int32_t)v, (int32_t)v,
                                         (int32_t)v));
    }
    assert(result_store_trace_count() == 256U);
    assert(result_store_append_trace(512U * 100U, 512, 512, 512));
    assert(result_store_trace_count() == 129U);
    assert(result_store_trace_interval_ms() == 800U);
    for (v = 513U; v < 600U; ++v) {
        assert(result_store_append_trace(v * 100U, (int32_t)v, (int32_t)v,
                                         (int32_t)v));
    }
    assert(result_store_trace_count() == 129U + (600U - 513U));
    assert(result_store_trace_count() <= 256U);

    /* First point is preserved, last point is the current latest pose. */
    assert(result_store_read_trace_page(0U, 1U, page, &count, &total));
    assert(count == 1U);
    assert(page[0].timestamp_ms == 0U && page[0].x_mm == 0 &&
           page[0].y_mm == 0 && page[0].heading_mdeg == 0);
    assert(result_store_read_trace_page(result_store_trace_count() - 1U, 1U,
                                        page, &count, &total));
    assert(total == result_store_trace_count());
    assert(page[0].timestamp_ms == 59900U && page[0].x_mm == 599 &&
           page[0].heading_mdeg == 599);
    /* Offset == total yields END-only page with count 0. */
    assert(result_store_read_trace_page(total, 8U, page, &count, &end_total));
    assert(count == 0U && end_total == total);
    /* Offset beyond total / invalid limit rejected. */
    assert(!result_store_read_trace_page(total + 1U, 8U, page, &count, &total));
    assert(!result_store_read_trace_page(0U, 0U, page, &count, &total));
    assert(!result_store_read_trace_page(0U, 9U, page, &count, &total));
    /* Stable pagination over the compressed array. */
    offset = 0U;
    while (offset < total) {
        uint32_t before = result_store_version();
        assert(result_store_read_trace_page(offset, 8U, page, &count, &total));
        assert(count <= 8U);
        assert(result_store_version() == before);
        if (count > 0U) {
            assert(page[0].timestamp_ms >= (uint32_t)(offset * 0U));
        }
        offset += count;
        if (count == 0U) {
            break;
        }
    }
    assert(offset == total);
}

static void test_samples_capacity_and_version(void)
{
    sample_record_t s;
    sample_record_t page[8];
    uint32_t count = 0U;
    uint32_t total = 0U;
    uint32_t i;
    uint32_t version;

    result_store_init();
    result_store_begin_run(5U, 6U, 7U, 8U);
    assert(result_store_current_run_id() == 5U);
    assert(!result_store_samples_full());
    for (i = 0U; i < 128U; ++i) {
        s = make_sample(5U, (uint8_t)(i % 32U), i * 10U, (int16_t)(i * 10));
        assert(result_store_append_sample(&s));
    }
    assert(result_store_sample_count() == 128U);
    assert(result_store_samples_full());
    assert(!result_store_has_result() == false);
    s = make_sample(5U, 0U, 9999U, 111);
    assert(!result_store_append_sample(&s));
    assert(result_store_sample_count() == 128U);
    {
        result_summary_t summary;
        assert(result_store_get_summary(&summary));
        assert(summary.records_truncated == 1U);
        assert(summary.sample_count == 128U);
        assert(summary.run_id == 5U && summary.route_id == 6U &&
               summary.route_crc == 7U && summary.calibration_version == 8U);
    }
    assert(result_store_read_sample_page(120U, 8U, page, &count, &total));
    assert(count == 8U && total == 128U);
    assert(page[0].timestamp_ms == 1200U);
    assert(page[0].gas_adc == 1200);
    assert(page[0].gas_permille ==
           (int16_t)((1200 * 1000 + 2047) / 4095));
    assert(!result_store_read_sample_page(129U, 8U, page, &count, &total));

    /* Result replacement tracking and version increments. */
    version = result_store_version();
    result_store_begin_run(9U, 6U, 7U, 8U);
    assert(result_store_version() > version);
    assert(result_store_replaced_run_id() == 5U);
    assert(result_store_current_run_id() == 9U);
    assert(result_store_sample_count() == 0U);
    assert(result_store_trace_count() == 0U);
    assert(result_store_trace_interval_ms() == 100U);
    {
        result_summary_t summary;
        assert(result_store_get_summary(&summary));
        assert(summary.records_truncated == 0U);
    }
    version = result_store_version();
    result_store_finalize(MISSION_STATE_COMPLETED, MISSION_FAULT_NONE, 2U,
                          12345U, 3U, 4U);
    assert(result_store_version() > version);
    {
        result_summary_t summary;
        assert(result_store_get_summary(&summary));
        assert(summary.state == MISSION_STATE_COMPLETED);
        assert(summary.fault == MISSION_FAULT_NONE);
        assert(summary.reached_count == 2U);
        assert(summary.max_control_interval_us == 12345U);
        assert(summary.rx_overflow == 3U);
        assert(summary.tx_dropped == 4U);
    }
    version = result_store_version();
    result_store_clear();
    assert(result_store_version() > version);
    assert(!result_store_has_result());
    assert(result_store_current_run_id() == 0U);
    assert(result_store_replaced_run_id() == 9U);
    result_store_reset();
    assert(result_store_replaced_run_id() == 0U);
}

static void test_terminal_trace_update(void)
{
    trace_record_t rec;
    uint32_t count = 0U;
    uint32_t total = 0U;

    result_store_init();
    result_store_begin_run(1U, 1U, 1U, 1U);
    result_store_append_trace(0U, 0, 0, 90000);
    result_store_append_trace(2000U, 0, 0, 90000);
    /* Same pose at terminal updates the last timestamp, no duplicate. */
    result_store_terminal_trace(2500U, 0, 0, 90000);
    assert(result_store_trace_count() == 2U);
    assert(result_store_read_trace_page(1U, 1U, &rec, &count, &total));
    assert(rec.timestamp_ms == 2500U);
    /* Different pose appends new final point. */
    result_store_terminal_trace(2600U, 10, 20, 90000);
    assert(result_store_trace_count() == 3U);
    assert(result_store_read_trace_page(2U, 1U, &rec, &count, &total));
    assert(rec.timestamp_ms == 2600U && rec.x_mm == 10 && rec.y_mm == 20);
}

int main(void)
{
    test_trace_compression();
    test_samples_capacity_and_version();
    test_terminal_trace_update();
    puts("test_result_store PASS");
    return 0;
}
