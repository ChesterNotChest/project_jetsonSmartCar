#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mission/result_store.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            exit(1);                                                          \
        }                                                                     \
    } while (0)

static int16_t gas_permille_ref(int raw_adc)
{
    if (raw_adc < 0 || raw_adc > 4095) {
        return -1;
    }
    return (int16_t)(((int32_t)raw_adc * 1000 + 2047) / 4095);
}

static int32_t pm_course_milli_ref(int raw_adc)
{
    if (raw_adc < 0 || raw_adc > 4095) {
        return -1;
    }
    return 170 * raw_adc - 100;
}

static void put_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static void put_u32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static sample_record_t make_record(uint32_t run_id, uint8_t point_index,
                                   uint32_t timestamp_ms, int gas_raw,
                                   int pm_raw, uint8_t gas_q, uint8_t pm_q,
                                   uint8_t flags)
{
    sample_record_t r;

    memset(&r, 0, sizeof(r));
    r.run_id = run_id;
    r.timestamp_ms = timestamp_ms;
    r.x_mm = 0;
    r.y_mm = 800;
    r.heading_mdeg = 90000;
    r.gas_adc = (int16_t)((gas_q == (uint8_t)SAMPLE_QUALITY_OK) ? gas_raw : -1);
    r.gas_permille =
        (gas_q == (uint8_t)SAMPLE_QUALITY_OK) ? gas_permille_ref(gas_raw) : -1;
    r.pm_adc = (int16_t)((pm_q == (uint8_t)SAMPLE_QUALITY_OK ||
                          (pm_q == (uint8_t)SAMPLE_QUALITY_INVALID &&
                           pm_raw >= 0 && pm_raw <= 4095))
                             ? pm_raw
                             : -1);
    r.pm_course_milli =
        (r.pm_adc >= 0) ? pm_course_milli_ref(r.pm_adc) : -1;
    r.point_index = point_index;
    r.gas_quality = gas_q;
    r.pm_quality = pm_q;
    r.flags = flags;
    return r;
}

static void test_layout_and_flags(void)
{
    CHECK(sizeof(sample_record_t) == 36U);
    CHECK(sizeof(trace_record_t) == 16U);
    CHECK(offsetof(sample_record_t, run_id) == 0U);
    CHECK(offsetof(sample_record_t, timestamp_ms) == 4U);
    CHECK(offsetof(sample_record_t, x_mm) == 8U);
    CHECK(offsetof(sample_record_t, y_mm) == 12U);
    CHECK(offsetof(sample_record_t, heading_mdeg) == 16U);
    CHECK(offsetof(sample_record_t, pm_course_milli) == 20U);
    CHECK(offsetof(sample_record_t, gas_adc) == 24U);
    CHECK(offsetof(sample_record_t, gas_permille) == 26U);
    CHECK(offsetof(sample_record_t, pm_adc) == 28U);
    CHECK(offsetof(sample_record_t, point_index) == 30U);
    CHECK(offsetof(sample_record_t, gas_quality) == 31U);
    CHECK(offsetof(sample_record_t, pm_quality) == 32U);
    CHECK(offsetof(sample_record_t, flags) == 33U);
    CHECK(offsetof(sample_record_t, reserved) == 34U);

    /* bit0 calibration; bits1-2 MQ-2 formula; bits3-4 PM2.5 formula. */
    CHECK(SAMPLE_FLAG_CALIBRATED == 0x01U);
    CHECK(SAMPLE_FLAG_MQ2_FORMULA(0U) == 0x00U);
    CHECK(SAMPLE_FLAG_MQ2_FORMULA(1U) == 0x02U);
    CHECK(SAMPLE_FLAG_MQ2_FORMULA(3U) == 0x06U);
    CHECK(SAMPLE_FLAG_PM_FORMULA(0U) == 0x00U);
    CHECK(SAMPLE_FLAG_PM_FORMULA(1U) == 0x08U);
    CHECK(SAMPLE_FLAG_PM_FORMULA(3U) == 0x18U);
    CHECK(SAMPLE_FLAG_COURSE_UNCONFIGURED == 0x0AU);
    CHECK((SAMPLE_FLAG_COURSE_UNCONFIGURED & SAMPLE_FLAG_CALIBRATED) == 0U);
    CHECK((SAMPLE_FLAG_COURSE_UNCONFIGURED | SAMPLE_FLAG_CALIBRATED) == 0x0BU);

    CHECK(strcmp(sample_quality_name(SAMPLE_QUALITY_OK), "OK") == 0);
    CHECK(strcmp(sample_quality_name(SAMPLE_QUALITY_TIMEOUT), "TIMEOUT") == 0);
    CHECK(strcmp(sample_quality_name(SAMPLE_QUALITY_INVALID), "INVALID") == 0);
    CHECK(strcmp(mission_fault_name(MISSION_FAULT_SAMPLE_TIMEOUT),
                 "SAMPLE_TIMEOUT") == 0);
    CHECK(strcmp(mission_fault_name(MISSION_FAULT_SAMPLE_INVALID),
                 "SAMPLE_INVALID") == 0);
    CHECK(strcmp(mission_fault_name(MISSION_FAULT_SAMPLE_CAPACITY),
                 "SAMPLE_CAPACITY") == 0);
}

static void test_formulas_and_fixed_records(void)
{
    sample_record_t r;
    sample_record_t page[8];
    sample_record_t stored;
    uint32_t count = 0U;
    uint32_t total = 0U;
    uint8_t expected[36];

    /* Course formula vectors (integer division / milli units). */
    CHECK(gas_permille_ref(2048) == 500);
    CHECK(gas_permille_ref(4095) == 1000);
    CHECK(gas_permille_ref(0) == 0);
    CHECK(gas_permille_ref(-1) == -1);
    CHECK(pm_course_milli_ref(100) == 16900);
    CHECK(pm_course_milli_ref(0) == -100);
    CHECK(pm_course_milli_ref(4095) == 696050);
    CHECK(pm_course_milli_ref(-1) == -1);

    result_store_init();
    result_store_begin_run(0x11223344U, 7U, 0xBEEFU, 3U);

    /* Normal fixed vector + exact 36-byte little-endian layout. */
    r = make_record(0x11223344U, 2U, 5200U, 2048, 100,
                    (uint8_t)SAMPLE_QUALITY_OK,
                    (uint8_t)SAMPLE_QUALITY_OK,
                    SAMPLE_FLAG_COURSE_UNCONFIGURED);
    CHECK(r.gas_adc == 2048 && r.gas_permille == 500);
    CHECK(r.pm_adc == 100 && r.pm_course_milli == 16900);
    memset(expected, 0, sizeof(expected));
    put_u32_le(expected + 0, 0x11223344U);
    put_u32_le(expected + 4, 5200U);
    put_u32_le(expected + 8, 0U);
    put_u32_le(expected + 12, 800U);
    put_u32_le(expected + 16, 90000U);
    put_u32_le(expected + 20, 16900U);
    put_u16_le(expected + 24, 2048U);
    put_u16_le(expected + 26, 500U);
    put_u16_le(expected + 28, 100U);
    expected[30] = 2U;
    expected[31] = (uint8_t)SAMPLE_QUALITY_OK;
    expected[32] = (uint8_t)SAMPLE_QUALITY_OK;
    expected[33] = SAMPLE_FLAG_COURSE_UNCONFIGURED;
    CHECK(memcmp(&r, expected, 36U) == 0);
    CHECK(result_store_append_sample(&r));

    /* Dual quality: valid gas, PM timeout -1/-1. */
    r = make_record(0x11223344U, 3U, 5300U, 4095, -1,
                    (uint8_t)SAMPLE_QUALITY_OK,
                    (uint8_t)SAMPLE_QUALITY_TIMEOUT,
                    SAMPLE_FLAG_COURSE_UNCONFIGURED);
    CHECK(r.gas_adc == 4095 && r.gas_permille == 1000);
    CHECK(r.pm_adc == -1 && r.pm_course_milli == -1);
    CHECK(result_store_append_sample(&r));

    /* Gas timeout + PM raw 0 -> negative course value retained, INVALID. */
    r = make_record(0x11223344U, 4U, 5400U, -1, 0,
                    (uint8_t)SAMPLE_QUALITY_TIMEOUT,
                    (uint8_t)SAMPLE_QUALITY_INVALID,
                    SAMPLE_FLAG_COURSE_UNCONFIGURED | SAMPLE_FLAG_CALIBRATED);
    CHECK(r.gas_adc == -1 && r.gas_permille == -1);
    CHECK(r.pm_adc == 0 && r.pm_course_milli == -100);
    CHECK(r.flags == 0x0BU);
    CHECK(result_store_append_sample(&r));

    /* PM raw 4095 -> 696050 milli OK. */
    r = make_record(0x11223344U, 5U, 5500U, 0, 4095,
                    (uint8_t)SAMPLE_QUALITY_OK,
                    (uint8_t)SAMPLE_QUALITY_OK,
                    SAMPLE_FLAG_COURSE_UNCONFIGURED);
    CHECK(r.gas_adc == 0 && r.gas_permille == 0);
    CHECK(r.pm_adc == 4095 && r.pm_course_milli == 696050);
    CHECK(result_store_append_sample(&r));

    CHECK(result_store_sample_count() == 4U);
    CHECK(result_store_read_sample_page(0U, 8U, page, &count, &total));
    CHECK(count == 4U && total == 4U);
    CHECK(page[0].point_index == 2U && page[0].timestamp_ms == 5200U);
    CHECK(page[0].gas_quality == (uint8_t)SAMPLE_QUALITY_OK);
    CHECK(page[0].pm_quality == (uint8_t)SAMPLE_QUALITY_OK);
    CHECK(page[0].flags == SAMPLE_FLAG_COURSE_UNCONFIGURED);
    CHECK(page[1].point_index == 3U);
    CHECK(page[1].gas_adc == 4095 && page[1].gas_permille == 1000);
    CHECK(page[1].pm_adc == -1 && page[1].pm_course_milli == -1);
    CHECK(page[1].pm_quality == (uint8_t)SAMPLE_QUALITY_TIMEOUT);
    CHECK(page[2].gas_adc == -1 && page[2].gas_quality ==
          (uint8_t)SAMPLE_QUALITY_TIMEOUT);
    CHECK(page[2].pm_adc == 0 && page[2].pm_course_milli == -100);
    CHECK(page[2].pm_quality == (uint8_t)SAMPLE_QUALITY_INVALID);
    CHECK(page[3].pm_course_milli == 696050);

    /* Stable re-read returns the same first record bytes. */
    CHECK(result_store_read_sample_page(0U, 1U, &stored, &count, &total));
    CHECK(count == 1U && total == 4U);
    CHECK(memcmp(&stored, &page[0], sizeof(sample_record_t)) == 0);
}

static void test_pagination_and_fault_summary(void)
{
    sample_record_t records[10];
    sample_record_t page[8];
    result_summary_t summary;
    uint32_t count = 0U;
    uint32_t total = 0U;
    uint32_t limit;
    uint32_t i;
    uint32_t version;

    result_store_init();
    CHECK(!result_store_get_summary(&summary));
    result_store_begin_run(11U, 22U, 0xABCDU, 3U);
    CHECK(result_store_current_run_id() == 11U);
    CHECK(result_store_get_summary(&summary));
    CHECK(summary.run_id == 11U && summary.route_id == 22U);
    CHECK(summary.route_crc == 0xABCDU && summary.calibration_version == 3U);
    CHECK(summary.sample_count == 0U && summary.records_truncated == 0U);

    version = result_store_version();
    for (i = 0U; i < 10U; i++) {
        records[i] = make_record(11U, (uint8_t)i, 1000U + i * 10U,
                                 (int)(i * 400U), (int)i * 100,
                                 (uint8_t)SAMPLE_QUALITY_OK,
                                 (uint8_t)SAMPLE_QUALITY_OK,
                                 SAMPLE_FLAG_COURSE_UNCONFIGURED);
        records[i].x_mm = (int32_t)i * 10;
        records[i].y_mm = -(int32_t)i * 20;
        records[i].heading_mdeg = 90000 + (int32_t)i;
        CHECK(result_store_append_sample(&records[i]));
        CHECK(result_store_version() > version);
        version = result_store_version();
    }
    CHECK(result_store_sample_count() == 10U);

    /* limit 1..8 paging is stable and ordered. */
    for (limit = 1U; limit <= 8U; limit++) {
        uint32_t offset = 0U;
        uint32_t version_before = result_store_version();
        while (offset < 10U) {
            CHECK(result_store_read_sample_page(offset, limit, page, &count,
                                                &total));
            CHECK(total == 10U);
            CHECK(count > 0U && count <= limit);
            CHECK(count <= 10U - offset);
            for (i = 0U; i < count; i++) {
                CHECK(memcmp(&page[i], &records[offset + i],
                             sizeof(sample_record_t)) == 0);
            }
            offset += count;
        }
        CHECK(offset == 10U);
        CHECK(result_store_version() == version_before);
    }

    /* END-only page and invalid arguments. */
    CHECK(result_store_read_sample_page(10U, 8U, page, &count, &total));
    CHECK(count == 0U && total == 10U);
    CHECK(!result_store_read_sample_page(11U, 8U, page, &count, &total));
    CHECK(!result_store_read_sample_page(0U, 0U, page, &count, &total));
    CHECK(!result_store_read_sample_page(0U, 9U, page, &count, &total));
    CHECK(!result_store_read_sample_page(0U, 8U, NULL, &count, &total));
    CHECK(!result_store_read_sample_page(0U, 8U, page, NULL, &total));
    CHECK(!result_store_read_sample_page(0U, 8U, page, &count, NULL));
    CHECK(!result_store_append_sample(NULL));

    result_store_finalize(MISSION_STATE_COMPLETED, MISSION_FAULT_NONE,
                          3U, 15000U, 1U, 2U);
    CHECK(result_store_get_summary(&summary));
    CHECK(summary.state == MISSION_STATE_COMPLETED);
    CHECK(summary.fault == MISSION_FAULT_NONE);
    CHECK(summary.sample_count == 10U);
    CHECK(summary.trace_count == 0U);
    CHECK(summary.reached_count == 3U);
    CHECK(summary.records_truncated == 0U);
    CHECK(summary.max_control_interval_us == 15000U);
    CHECK(summary.rx_overflow == 1U && summary.tx_dropped == 2U);

    /* Sampling fault tokens remain exact contract strings in summary. */
    result_store_begin_run(12U, 23U, 1U, 4U);
    CHECK(result_store_replaced_run_id() == 11U);
    result_store_append_sample(&records[0]);
    result_store_finalize(MISSION_STATE_FAULT, MISSION_FAULT_SAMPLE_TIMEOUT,
                          1U, 1000U, 0U, 0U);
    CHECK(result_store_get_summary(&summary));
    CHECK(summary.fault == MISSION_FAULT_SAMPLE_TIMEOUT);
    CHECK(strcmp(mission_fault_name(summary.fault), "SAMPLE_TIMEOUT") == 0);
    CHECK(summary.sample_count == 1U);
}

static void test_capacity_truncation_and_reset(void)
{
    static sample_record_t saved[128];
    sample_record_t records[128];
    sample_record_t overflow;
    sample_record_t page[8];
    result_summary_t summary;
    uint32_t count = 0U;
    uint32_t total = 0U;
    uint32_t i;
    uint32_t version;
    uint32_t version_before;

    result_store_init();
    result_store_begin_run(14U, 24U, 2U, 5U);
    for (i = 0U; i < 128U; i++) {
        records[i] = make_record(14U, (uint8_t)(i % 32U), 2000U + i * 5U,
                                 (int)(i * 31U), (int)i * 30,
                                 (uint8_t)SAMPLE_QUALITY_OK,
                                 (uint8_t)SAMPLE_QUALITY_OK,
                                 SAMPLE_FLAG_COURSE_UNCONFIGURED);
        CHECK(result_store_append_sample(&records[i]));
        saved[i] = records[i];
    }
    CHECK(result_store_sample_count() == 128U);
    CHECK(result_store_samples_full());
    CHECK(result_store_read_sample_page(0U, 8U, page, &count, &total));
    CHECK(count == 8U && total == 128U);
    CHECK(memcmp(&page[0], &records[0], sizeof(sample_record_t)) == 0);
    CHECK(result_store_read_sample_page(120U, 8U, page, &count, &total));
    CHECK(count == 8U && total == 128U);
    CHECK(memcmp(&page[7], &records[127], sizeof(sample_record_t)) == 0);

    /* 129th record is rejected: existing 128 records unchanged and truncated
     * set, with one version bump for the truncation flag. */
    overflow = make_record(14U, 9U, 9999U, 123, 456,
                           (uint8_t)SAMPLE_QUALITY_OK,
                           (uint8_t)SAMPLE_QUALITY_OK,
                           SAMPLE_FLAG_COURSE_UNCONFIGURED);
    version_before = result_store_version();
    CHECK(!result_store_append_sample(&overflow));
    CHECK(result_store_version() > version_before);
    CHECK(result_store_sample_count() == 128U);
    CHECK(result_store_samples_full());
    CHECK(result_store_get_summary(&summary));
    CHECK(summary.records_truncated == 1U);
    CHECK(summary.sample_count == 128U);
    version = result_store_version();
    CHECK(!result_store_append_sample(&overflow));
    CHECK(result_store_version() == version);
    for (i = 0U; i < 128U; i++) {
        CHECK(result_store_read_sample_page(i, 1U, page, &count, &total));
        CHECK(count == 1U && total == 128U);
        CHECK(memcmp(&page[0], &saved[i], sizeof(sample_record_t)) == 0);
    }

    /* Capacity failure maps to SAMPLE_CAPACITY while preserving records. */
    result_store_finalize(MISSION_STATE_FAULT, MISSION_FAULT_SAMPLE_CAPACITY,
                          4U, 2500U, 0U, 0U);
    CHECK(result_store_get_summary(&summary));
    CHECK(summary.fault == MISSION_FAULT_SAMPLE_CAPACITY);
    CHECK(strcmp(mission_fault_name(summary.fault), "SAMPLE_CAPACITY") == 0);
    CHECK(summary.records_truncated == 1U);
    CHECK(summary.sample_count == 128U);

    /* New run clears samples/truncation and replaces old result. */
    version_before = result_store_version();
    result_store_begin_run(15U, 25U, 3U, 6U);
    CHECK(result_store_version() > version_before);
    CHECK(result_store_replaced_run_id() == 14U);
    CHECK(result_store_current_run_id() == 15U);
    CHECK(result_store_sample_count() == 0U);
    CHECK(!result_store_samples_full());
    CHECK(result_store_get_summary(&summary));
    CHECK(summary.run_id == 15U && summary.sample_count == 0U);
    CHECK(summary.records_truncated == 0U);
    CHECK(result_store_read_sample_page(0U, 8U, page, &count, &total));
    CHECK(count == 0U && total == 0U);

    /* Reset/clear returns empty state and version semantics remain stable. */
    result_store_clear();
    CHECK(!result_store_has_result());
    CHECK(result_store_current_run_id() == 0U);
    CHECK(result_store_replaced_run_id() == 15U);
    CHECK(result_store_sample_count() == 0U);
    result_store_reset();
    CHECK(result_store_replaced_run_id() == 0U);
    CHECK(result_store_sample_count() == 0U);
}

int main(void)
{
    test_layout_and_flags();
    test_formulas_and_fixed_records();
    test_pagination_and_fault_summary();
    test_capacity_truncation_and_reset();
    printf("test_result_samples: PASS\n");
    return 0;
}
