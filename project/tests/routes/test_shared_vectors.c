/*
 * C side of the shared fixed vectors in
 * project/tests/protocol/fixtures/integrated_vectors.json.
 *
 * Every expected byte/long value is read from the fixture (fixed constants);
 * the test exercises the real route_store/result_store/route_service/
 * calibration/flash_store implementations and never computes the expected
 * CRC/record bytes with the same functions under test.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host_sim.h"
#include "mission/polyline_mission.h"
#include "mission/result_store.h"
#include "mission/route_store.h"
#include "motion/calibration.h"
#include "motion/motion_control.h"
#include "platform/calibration_persist.h"
#include "platform/flash_store.h"
#include "serial/protocol_codec.h"
#include "serial/route_service.h"

/* ------------------------------------------------------------------------- */
/* Minimal fixture accessor (the fixture has unique flat keys)                */
/* ------------------------------------------------------------------------- */

static char g_json[65536];

uint32_t LOS_IntLock(void)
{
    return 0U;
}

void LOS_IntRestore(uint32_t state)
{
    (void)state;
}

void motion_get_wheel_state(motion_wheel_state_t out[MOTION_WHEEL_COUNT])
{
    memset(out, 0, sizeof(motion_wheel_state_t) * MOTION_WHEEL_COUNT);
}

static void load_fixture(const char *path)
{
    FILE *file = fopen(path, "rb");
    long size;

    if (file == NULL) {
        fprintf(stderr, "cannot open fixture: %s\n", path);
        exit(1);
    }
    assert(fseek(file, 0L, SEEK_END) == 0);
    size = ftell(file);
    assert(size > 0 && (size_t)size < sizeof(g_json));
    assert(fseek(file, 0L, SEEK_SET) == 0);
    assert(fread(g_json, 1U, (size_t)size, file) == (size_t)size);
    g_json[size] = '\0';
    assert(fclose(file) == 0);
}

static const char *find_value(const char *key)
{
    char pattern[128];
    const char *p;
    int written = snprintf(pattern, sizeof(pattern), "\"%s\"", key);

    assert(written > 0 && (size_t)written < sizeof(pattern));
    p = strstr(g_json, pattern);
    assert(p != NULL);
    p += strlen(pattern);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    assert(*p == ':');
    ++p;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    return p;
}

static long long json_i64(const char *key)
{
    const char *p = find_value(key);
    char *end = NULL;
    long long value = strtoll(p, &end, 10);

    assert(end != p);
    return value;
}

static uint32_t json_u32(const char *key)
{
    long long value = json_i64(key);
    assert(value >= 0 && value <= (long long)UINT32_MAX);
    return (uint32_t)value;
}

static int32_t json_i32(const char *key)
{
    long long value = json_i64(key);
    assert(value >= INT32_MIN && value <= INT32_MAX);
    return (int32_t)value;
}

static void json_string(const char *key, char *out, size_t cap)
{
    const char *p = find_value(key);
    size_t n = 0U;

    assert(cap > 0U);
    assert(*p == '"');
    ++p;
    while (*p != '"') {
        char value;
        assert(*p != '\0');
        if (*p == '\\') {
            ++p;
            switch (*p) {
            case 'n':
                value = '\n';
                break;
            case 'r':
                value = '\r';
                break;
            case 't':
                value = '\t';
                break;
            case '"':
                value = '"';
                break;
            case '\\':
                value = '\\';
                break;
            case '/':
                value = '/';
                break;
            default:
                assert(0 && "unsupported JSON escape");
                value = '\0';
                break;
            }
        } else {
            value = *p;
        }
        assert(n + 1U < cap);
        out[n++] = value;
        ++p;
    }
    out[n] = '\0';
}

static uint8_t hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return (uint8_t)(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return (uint8_t)(c - 'a') + 10U;
    }
    if (c >= 'A' && c <= 'F') {
        return (uint8_t)(c - 'A') + 10U;
    }
    assert(0 && "bad hex digit");
    return 0U;
}

static size_t decode_hex(const char *hex, uint8_t *out, size_t cap)
{
    size_t hex_len = strlen(hex);
    size_t len;
    size_t i;

    assert(hex_len % 2U == 0U);
    len = hex_len / 2U;
    assert(len <= cap);
    for (i = 0U; i < len; ++i) {
        out[i] = (uint8_t)((hex_nibble(hex[i * 2U]) << 4) |
                           hex_nibble(hex[i * 2U + 1U]));
    }
    return len;
}

static size_t json_hex(const char *key, uint8_t *out, size_t cap)
{
    char hex[4096];
    json_string(key, hex, sizeof(hex));
    return decode_hex(hex, out, cap);
}

/* ------------------------------------------------------------------------- */
/* Flash backend and test helpers                                             */
/* ------------------------------------------------------------------------- */

static uint8_t g_flash_mem[2U * FLASH_STORE_PAGE_BYTES];

static int flash_read_mem(uint32_t offset, void *data, size_t size)
{
    assert(offset + size <= sizeof(g_flash_mem));
    memcpy(data, g_flash_mem + offset, size);
    return 0;
}

static int flash_erase_mem(uint32_t page)
{
    assert(page < 2U);
    memset(g_flash_mem + page * FLASH_STORE_PAGE_BYTES, 0xFF,
           FLASH_STORE_PAGE_BYTES);
    return 0;
}

static int flash_program_mem(uint32_t offset, uint32_t word)
{
    uint32_t old;

    assert(offset % 4U == 0U && offset + 4U <= sizeof(g_flash_mem));
    memcpy(&old, g_flash_mem + offset, 4U);
    assert((old & word) == word);
    memcpy(g_flash_mem + offset, &word, 4U);
    return 0;
}

void flash_store_at32_init(void)
{
    const flash_store_backend_t backend = {
        flash_read_mem, flash_erase_mem, flash_program_mem
    };
    flash_store_init(&backend);
}

typedef struct {
    char lines[32][260];
    int count;
} line_batch_t;

static void collect_lines(uint32_t now, line_batch_t *batch)
{
    int i;
    char line[257];

    memset(batch, 0, sizeof(*batch));
    for (i = 0; i < 100; ++i) {
        route_service_poll(now);
        route_service_tx_poll(now);
        while (host_sim_pop_tx_line(line, sizeof(line))) {
            assert(strlen(line) < 256U);
            if (batch->count < 32) {
                (void)snprintf(batch->lines[batch->count],
                               sizeof(batch->lines[0]), "%s\n", line);
                batch->count++;
            }
        }
    }
}

static void feed_frame(uint64_t session, uint32_t request,
                       const char *payload, uint32_t now)
{
    char frame[PROTOCOL_FRAME_MAX_BYTES + 1U];
    size_t len = protocol_encode_frame(frame, sizeof(frame), session, request,
                                       payload);
    assert(len > 0U);
    host_sim_push_rx(frame);
    route_service_poll(now);
}

static trace_record_t fixture_trace(int index)
{
    trace_record_t rec;
    char key[64];

    (void)snprintf(key, sizeof(key), "trace_%d_timestamp_ms", index);
    rec.timestamp_ms = json_u32(key);
    (void)snprintf(key, sizeof(key), "trace_%d_x_mm", index);
    rec.x_mm = json_i32(key);
    (void)snprintf(key, sizeof(key), "trace_%d_y_mm", index);
    rec.y_mm = json_i32(key);
    (void)snprintf(key, sizeof(key), "trace_%d_heading_mdeg", index);
    rec.heading_mdeg = json_i32(key);
    return rec;
}

static sample_record_t fixture_sample(void)
{
    sample_record_t rec;

    memset(&rec, 0, sizeof(rec));
    rec.run_id = json_u32("sample_run_id");
    rec.timestamp_ms = json_u32("sample_timestamp_ms");
    rec.x_mm = json_i32("sample_x_mm");
    rec.y_mm = json_i32("sample_y_mm");
    rec.heading_mdeg = json_i32("sample_heading_mdeg");
    rec.pm_course_milli = json_i32("sample_pm_course_milli");
    rec.gas_adc = (int16_t)json_i32("sample_gas_adc");
    rec.gas_permille = (int16_t)json_i32("sample_gas_permille");
    rec.pm_adc = (int16_t)json_i32("sample_pm_adc");
    rec.point_index = (uint8_t)json_u32("sample_point_index");
    rec.gas_quality = (uint8_t)json_u32("sample_gas_quality");
    rec.pm_quality = (uint8_t)json_u32("sample_pm_quality");
    rec.flags = (uint8_t)json_u32("sample_flags");
    rec.reserved[0] = (uint8_t)json_u32("sample_reserved0");
    rec.reserved[1] = (uint8_t)json_u32("sample_reserved1");
    return rec;
}

static calibration_state_t fixture_cal_state(void)
{
    calibration_state_t st;

    memset(&st, 0, sizeof(st));
    st.version = 4U;
    st.wheel_map[0] = 2U;
    st.wheel_map[1] = 1U;
    st.wheel_map[2] = 4U;
    st.wheel_map[3] = 3U;
    st.encoder_sign[0] = 1;
    st.encoder_sign[1] = -1;
    st.encoder_sign[2] = 1;
    st.encoder_sign[3] = -1;
    st.motor_sign[0] = -1;
    st.motor_sign[1] = 1;
    st.motor_sign[2] = -1;
    st.motor_sign[3] = 1;
    st.counts_per_m[0] = 5000U;
    st.counts_per_m[1] = 5200U;
    st.counts_per_m[2] = 4800U;
    st.counts_per_m[3] = 5100U;
    st.pwm_start[0] = 200U;
    st.pwm_start[1] = 220U;
    st.pwm_start[2] = 210U;
    st.pwm_start[3] = 230U;
    st.pwm_deadzone[0] = 0U;
    st.pwm_deadzone[1] = 10U;
    st.pwm_deadzone[2] = 0U;
    st.pwm_deadzone[3] = 10U;
    st.speed_deadzone_mm_s[0] = 0U;
    st.speed_deadzone_mm_s[1] = 5U;
    st.speed_deadzone_mm_s[2] = 0U;
    st.speed_deadzone_mm_s[3] = 5U;
    st.forward_scale_permille = 1000U;
    st.turn_effective_track_mm = 200U;
    st.turn_scale_permille = 1000U;
    st.max_speed_mm_s = 200U;
    st.pwm_max = 4000U;
    st.complete = 1U;
    st.verified_mask = 15U;
    st.calibrated = 1U;
    st.fault = (uint8_t)MOTION_FAULT_NONE;
    st.reserved0 = 0U;
    st.test.state = (uint8_t)CAL_TEST_STATE_COMPLETED;
    st.test.action = (uint8_t)CAL_TEST_ACTION_TURN_ANGLE;
    st.test.fault = (uint8_t)MOTION_FAULT_NONE;
    st.test.reserved0 = 0;
    st.test.wheel = -1;
    st.test.duration_ms = 9000U;
    st.test.elapsed_ms = 1234U;
    st.test.enc[0] = -100;
    st.test.enc[1] = 200;
    st.test.enc[2] = -300;
    st.test.enc[3] = 400;
    st.test.distance_mm = 1000;
    st.test.heading_delta_mdeg = 90000;
    return st;
}

static void assert_fixture_cal_params(const calibration_state_t *st)
{
    calibration_state_t expected = fixture_cal_state();

    assert(st->version == expected.version);
    assert(memcmp(st->wheel_map, expected.wheel_map,
                  sizeof(st->wheel_map)) == 0);
    assert(memcmp(st->encoder_sign, expected.encoder_sign,
                  sizeof(st->encoder_sign)) == 0);
    assert(memcmp(st->motor_sign, expected.motor_sign,
                  sizeof(st->motor_sign)) == 0);
    assert(memcmp(st->counts_per_m, expected.counts_per_m,
                  sizeof(st->counts_per_m)) == 0);
    assert(memcmp(st->pwm_start, expected.pwm_start,
                  sizeof(st->pwm_start)) == 0);
    assert(memcmp(st->pwm_deadzone, expected.pwm_deadzone,
                  sizeof(st->pwm_deadzone)) == 0);
    assert(memcmp(st->speed_deadzone_mm_s, expected.speed_deadzone_mm_s,
                  sizeof(st->speed_deadzone_mm_s)) == 0);
    assert(st->forward_scale_permille == expected.forward_scale_permille);
    assert(st->turn_effective_track_mm == expected.turn_effective_track_mm);
    assert(st->turn_scale_permille == expected.turn_scale_permille);
    assert(st->max_speed_mm_s == expected.max_speed_mm_s);
    assert(st->pwm_max == expected.pwm_max);
    assert(st->complete == expected.complete);
    assert(st->verified_mask == expected.verified_mask);
    assert(st->calibrated == expected.calibrated);
    assert(st->fault == expected.fault);
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */

static void test_route_crc_vector(void)
{
    route_data_t route;
    uint8_t canonical[64];
    uint8_t expected_canonical[64];
    size_t canonical_len;
    size_t expected_len;
    uint16_t crc;
    uint16_t fixture_crc;
    long long fixture_decimal;

    memset(&route, 0, sizeof(route));
    route.route_id = 1U;
    route.count = 2U;
    route.speed_mm_s = 100U;
    route.turn_rate_mdeg_s = 20000U;
    route.policy = (uint8_t)ROUTE_POLICY_CONTINUE;
    route.points[0].x_mm = 0;
    route.points[0].y_mm = 0;
    route.points[0].sample = 0U;
    route.points[0].dwell_ms = 0U;
    route.points[1].x_mm = 0;
    route.points[1].y_mm = 800;
    route.points[1].sample = 1U;
    route.points[1].dwell_ms = 1000U;

    crc = route_store_crc16(&route);
    fixture_decimal = json_i64("route_crc_decimal");
    fixture_crc = (uint16_t)json_u32("route_crc_decimal");
    assert(fixture_decimal == 61443LL);
    assert(fixture_crc == 0xF003U);
    assert(crc == fixture_crc);
    /* Fixed constant from tests/protocol/fixtures/protocol_v1.json. */
    assert(crc == 0xF003U);

    /* Verify the canonical byte layout is exactly the fixture constant. */
    canonical[0] = (uint8_t)(route.route_id & 0xFFU);
    canonical[1] = (uint8_t)((route.route_id >> 8) & 0xFFU);
    canonical[2] = (uint8_t)((route.route_id >> 16) & 0xFFU);
    canonical[3] = (uint8_t)((route.route_id >> 24) & 0xFFU);
    canonical[4] = (uint8_t)(route.count & 0xFFU);
    canonical[5] = (uint8_t)((route.count >> 8) & 0xFFU);
    canonical[6] = (uint8_t)(route.speed_mm_s & 0xFFU);
    canonical[7] = (uint8_t)((route.speed_mm_s >> 8) & 0xFFU);
    canonical[8] = (uint8_t)(route.turn_rate_mdeg_s & 0xFFU);
    canonical[9] = (uint8_t)((route.turn_rate_mdeg_s >> 8) & 0xFFU);
    canonical[10] = (uint8_t)((route.turn_rate_mdeg_s >> 16) & 0xFFU);
    canonical[11] = (uint8_t)((route.turn_rate_mdeg_s >> 24) & 0xFFU);
    canonical[12] = route.policy;
    canonical_len = 13U;
    {
        uint16_t i;
        for (i = 0U; i < route.count; ++i) {
            uint32_t x = (uint32_t)route.points[i].x_mm;
            uint32_t y = (uint32_t)route.points[i].y_mm;
            canonical[canonical_len++] = (uint8_t)(x & 0xFFU);
            canonical[canonical_len++] = (uint8_t)((x >> 8) & 0xFFU);
            canonical[canonical_len++] = (uint8_t)((x >> 16) & 0xFFU);
            canonical[canonical_len++] = (uint8_t)((x >> 24) & 0xFFU);
            canonical[canonical_len++] = (uint8_t)(y & 0xFFU);
            canonical[canonical_len++] = (uint8_t)((y >> 8) & 0xFFU);
            canonical[canonical_len++] = (uint8_t)((y >> 16) & 0xFFU);
            canonical[canonical_len++] = (uint8_t)((y >> 24) & 0xFFU);
            canonical[canonical_len++] = route.points[i].sample;
            canonical[canonical_len++] =
                (uint8_t)(route.points[i].dwell_ms & 0xFFU);
            canonical[canonical_len++] =
                (uint8_t)((route.points[i].dwell_ms >> 8) & 0xFFU);
        }
    }
    expected_len = json_hex("route_canonical_hex", expected_canonical,
                            sizeof(expected_canonical));
    assert((size_t)json_u32("route_canonical_bytes") == canonical_len);
    assert(expected_len == canonical_len);
    assert(memcmp(canonical, expected_canonical, canonical_len) == 0);
}

static void test_record_bytes_and_wire_vectors(void)
{
    trace_record_t traces[8];
    sample_record_t sample = fixture_sample();
    uint8_t bytes[64];
    uint8_t expected[256];
    size_t expected_len;
    uint32_t i;
    uint32_t trace_count = json_u32("trace_count");
    uint32_t summary_run_id = json_u32("summary_run_id");
    result_summary_t summary;
    char line[257];
    line_batch_t batch;
    uint64_t session = 0U;
    char session_hex[32];
    char payload[128];
    uint32_t req_summary;
    uint32_t req_trace;
    uint32_t req_samples;

    assert(sizeof(trace_record_t) == 16U);
    assert(sizeof(sample_record_t) == 36U);
    assert(sizeof(result_summary_t) == 52U);
    assert(trace_count == 8U);

    json_string("session_hex", session_hex, sizeof(session_hex));
    assert(protocol_parse_hex_session(session_hex, &session));
    req_summary = json_u32("request_summary");
    req_trace = json_u32("request_trace");
    req_samples = json_u32("request_samples");

    /* Fixed byte layout of trace records. */
    for (i = 0U; i < trace_count; ++i) {
        char key[48];
        traces[i] = fixture_trace((int)i);
        memcpy(bytes, &traces[i], sizeof(traces[i]));
        (void)snprintf(key, sizeof(key), "trace_%u_bytes_hex", i);
        expected_len = json_hex(key, expected, sizeof(expected));
        assert(expected_len == sizeof(traces[i]));
        assert(memcmp(bytes, expected, expected_len) == 0);
    }

    /* Fixed byte layout of the 36-byte sample record. */
    memcpy(bytes, &sample, sizeof(sample));
    expected_len = json_hex("sample_bytes_hex", expected, sizeof(expected));
    assert(expected_len == sizeof(sample));
    assert(memcmp(bytes, expected, expected_len) == 0);

    /* Start route service and bind the fixed session. */
    host_sim_reset();
    route_service_init();
    route_service_set_telemetry_enabled(false);
    feed_frame(session, 1U, "OPEN", 100U);
    collect_lines(100U, &batch);
    assert(batch.count >= 1);

    /* Populate the result store through its public API with the fixture
     * scenario, then compare the real summary struct bytes. */
    result_store_begin_run(json_u32("summary_run_id"),
                           json_u32("summary_route_id"),
                           json_u32("summary_route_crc"),
                           json_u32("summary_calibration_version"));
    for (i = 0U; i < trace_count; ++i) {
        assert(result_store_append_trace(traces[i].timestamp_ms,
                                         traces[i].x_mm, traces[i].y_mm,
                                         traces[i].heading_mdeg));
    }
    assert(result_store_append_sample(&sample));
    result_store_mark_truncated();
    result_store_finalize(
        (mission_state_t)json_u32("summary_state_code"),
        (mission_fault_t)json_u32("summary_fault_code"),
        (uint16_t)json_u32("summary_reached_count"),
        json_u32("summary_max_control_interval_us"),
        json_u32("summary_rx_overflow"),
        json_u32("summary_tx_dropped"));

    assert(result_store_get_summary(&summary));
    assert(summary.run_id == summary_run_id);
    assert(summary.route_id == json_u32("summary_route_id"));
    assert(summary.route_crc == json_u32("summary_route_crc"));
    assert((uint32_t)summary.state == json_u32("summary_state_code"));
    assert((uint32_t)summary.fault == json_u32("summary_fault_code"));
    json_string("summary_state_name", line, sizeof(line));
    assert(strcmp(mission_state_name(summary.state), line) == 0);
    json_string("summary_fault_name", line, sizeof(line));
    assert(strcmp(mission_fault_name(summary.fault), line) == 0);
    assert((uint32_t)summary.reached_count ==
           json_u32("summary_reached_count"));
    assert((uint32_t)summary.sample_count ==
           json_u32("summary_sample_count"));
    assert((uint32_t)summary.trace_count == json_u32("summary_trace_count"));
    assert((uint32_t)summary.records_truncated ==
           json_u32("summary_records_truncated"));
    assert(summary.trace_interval_ms == json_u32("summary_trace_interval_ms"));
    assert(summary.rx_overflow == json_u32("summary_rx_overflow"));
    assert(summary.tx_dropped == json_u32("summary_tx_dropped"));
    assert(summary.max_control_interval_us ==
           json_u32("summary_max_control_interval_us"));
    assert(summary.calibration_version ==
           json_u32("summary_calibration_version"));
    assert((uint32_t)summary.valid == json_u32("summary_valid"));
    memcpy(bytes, &summary, sizeof(summary));
    expected_len = json_hex("summary_bytes_hex", expected, sizeof(expected));
    assert(expected_len == sizeof(summary));
    assert(memcmp(bytes, expected, expected_len) == 0);

    /* RESULT SUMMARY wire vector (request 2). */
    (void)snprintf(payload, sizeof(payload), "RESULT|%u|SUMMARY|0|1",
                   summary_run_id);
    feed_frame(session, req_summary, payload, 200U);
    collect_lines(200U, &batch);
    assert(batch.count == 2);
    json_string("summary_item_line", line, sizeof(line));
    assert(strcmp(batch.lines[0], line) == 0);
    json_string("summary_end_line", line, sizeof(line));
    assert(strcmp(batch.lines[1], line) == 0);

    /* RESULT TRACE 8-record page wire vector (request 3). */
    (void)snprintf(payload, sizeof(payload), "RESULT|%u|TRACE|0|8",
                   summary_run_id);
    feed_frame(session, req_trace, payload, 300U);
    collect_lines(300U, &batch);
    assert(batch.count == 9);
    for (i = 0U; i < trace_count; ++i) {
        char key[48];
        (void)snprintf(key, sizeof(key), "trace_%u_line", i);
        json_string(key, line, sizeof(line));
        assert(strcmp(batch.lines[i], line) == 0);
    }
    json_string("trace_end_line", line, sizeof(line));
    assert(strcmp(batch.lines[8], line) == 0);

    /* RESULT SAMPLES wire vector (request 4). */
    (void)snprintf(payload, sizeof(payload), "RESULT|%u|SAMPLES|0|8",
                   summary_run_id);
    feed_frame(session, req_samples, payload, 400U);
    collect_lines(400U, &batch);
    assert(batch.count == 2);
    json_string("sample_item_line", line, sizeof(line));
    assert(strcmp(batch.lines[0], line) == 0);
    json_string("sample_end_line", line, sizeof(line));
    assert(strcmp(batch.lines[1], line) == 0);
}

static void test_cal1_and_flash_vectors(void)
{
    calibration_state_t state = fixture_cal_state();
    calibration_state_t loaded;
    uint8_t blob[256];
    uint8_t expected_blob[256];
    uint8_t expected_payload[256];
    uint8_t expected_header[24];
    uint8_t expected_prefix[152];
    uint8_t flash_copy[sizeof(g_flash_mem)];
    size_t blob_len = 0U;
    size_t expected_len;
    size_t expected_payload_len;
    size_t expected_header_len;
    size_t expected_prefix_len;
    uint32_t i;
    flash_store_info_t info;
    calibration_result_t result;
    char crc_text[32];
    char payload_text[256];
    char line[257];
    char frame[PROTOCOL_FRAME_MAX_BYTES + 1U];
    uint64_t session = 0U;
    char session_hex[32];
    size_t frame_len;
    uint32_t req_diag;

    /* CAL1 export bytes against the fixed fixture constant. */
    calibration_init();
    assert(calibration_import_state(&state) == 0);
    calibration_get_state(&loaded);
    assert(loaded.calibrated == 1U && loaded.version == 4U &&
           loaded.verified_mask == 15U);
    assert(calibration_blob_size() == 126U);
    assert(calibration_export_blob(blob, sizeof(blob), &blob_len) == 0);
    assert(blob_len == 126U);
    expected_len = json_hex("cal1_blob_hex", expected_blob,
                            sizeof(expected_blob));
    assert(expected_len == blob_len);
    assert(memcmp(blob, expected_blob, blob_len) == 0);
    assert(memcmp(blob, "CAL1", 4U) == 0);

    expected_payload_len = json_hex("cal1_payload_hex", expected_payload,
                                    sizeof(expected_payload));
    assert(expected_payload_len == 114U);
    assert(memcmp(blob + 8U, expected_payload, 114U) == 0);
    {
        uint32_t stored_crc;
        memcpy(&stored_crc, blob + 122U, 4U);
        (void)snprintf(crc_text, sizeof(crc_text), "%08lX",
                       (unsigned long)stored_crc);
        json_string("cal1_crc32_hex", line, sizeof(line));
        assert(strcmp(crc_text, line) == 0);
    }

    /* Import from the fixture blob itself and re-export. */
    calibration_init();
    assert(calibration_import_blob(expected_blob, expected_len) == 0);
    calibration_get_state(&loaded);
    assert_fixture_cal_params(&loaded);
    assert(loaded.test.state == (uint8_t)CAL_TEST_STATE_COMPLETED);
    assert(loaded.test.action == (uint8_t)CAL_TEST_ACTION_TURN_ANGLE);
    assert(loaded.test.wheel == -1);
    assert(loaded.test.heading_delta_mdeg == 90000);
    {
        uint8_t reexport[256];
        size_t reexport_len = 0U;
        assert(calibration_export_blob(reexport, sizeof(reexport),
                                       &reexport_len) == 0);
        assert(reexport_len == expected_len);
        assert(memcmp(reexport, expected_blob, expected_len) == 0);
    }

    /* Flash two-page backend, generation 1 / slot 0 fixed page bytes. */
    memset(g_flash_mem, 0xFF, sizeof(g_flash_mem));
    flash_store_at32_init();
    assert(flash_store_save(blob, blob_len, true) == FLASH_STORE_OK);
    flash_store_info(&info);
    assert(info.schema == 1U && info.length == 126U &&
           info.generation == json_u32("flash_generation") &&
           info.slot == (int)json_i32("flash_slot"));
    assert(info.valid[0] && !info.valid[1]);
    (void)snprintf(crc_text, sizeof(crc_text), "%08lX",
                   (unsigned long)info.crc);
    json_string("flash_crc_hex", line, sizeof(line));
    assert(strcmp(crc_text, line) == 0);

    expected_header_len = json_hex("flash_header_hex", expected_header,
                                   sizeof(expected_header));
    assert(expected_header_len == 24U);
    assert(memcmp(g_flash_mem, expected_header, 24U) == 0);
    expected_prefix_len = json_hex("flash_page0_prefix_hex", expected_prefix,
                                   sizeof(expected_prefix));
    assert(expected_prefix_len == 152U);
    assert(memcmp(g_flash_mem, expected_prefix, expected_prefix_len) == 0);
    json_string("flash_commit_hex", line, sizeof(line));
    {
        char commit_hex[16];
        for (i = 0U; i < 4U; ++i) {
            (void)snprintf(commit_hex + i * 2U, 3U, "%02X",
                           g_flash_mem[20U + i]);
        }
        assert(strcmp(commit_hex, line) == 0);
    }
    for (i = 152U; i < sizeof(g_flash_mem); ++i) {
        assert(g_flash_mem[i] == 0xFFU);
    }
    memcpy(flash_copy, g_flash_mem, sizeof(flash_copy));

    /* Simulated reboot: RAM defaults, restore from the fixed Flash record. */
    calibration_init();
    calibration_get_state(&loaded);
    assert(loaded.calibrated == 0U && loaded.version == 0U);
    assert(route_car_calibration_restore() == 0);
    calibration_get_state(&loaded);
    assert_fixture_cal_params(&loaded);
    assert(loaded.test.state == (uint8_t)CAL_TEST_STATE_IDLE);
    assert(loaded.test.action == (uint8_t)CAL_TEST_ACTION_NONE);
    assert(loaded.test.wheel == -1);
    assert(calibration_persist_generation() ==
           json_u32("flash_generation"));
    assert(memcmp(g_flash_mem, flash_copy, sizeof(g_flash_mem)) == 0);

    /* DIAG payload + framed response fixed bytes. */
    assert(calibration_persist_command("DIAG", &result) == 0);
    assert(result.ok && strcmp(result.action_name, "DIAG") == 0);
    json_string("diag_payload", line, sizeof(line));
    assert(strcmp(result.payload, line) == 0);
    json_string("session_hex", session_hex, sizeof(session_hex));
    assert(protocol_parse_hex_session(session_hex, &session));
    req_diag = json_u32("request_diag");
    (void)snprintf(payload_text, sizeof(payload_text),
                   "OK|CALIBRATE|DIAG|%s", result.payload);
    frame_len = protocol_encode_frame(frame, sizeof(frame), session, req_diag,
                                      payload_text);
    assert(frame_len > 0U);
    json_string("diag_line", line, sizeof(line));
    assert(strcmp(frame, line) == 0);
}

int main(int argc, char **argv)
{
    const char *path = (argc > 1) ? argv[1]
                                  : "../protocol/fixtures/integrated_vectors.json";
    load_fixture(path);
    assert(json_u32("schema_version") == 1U);
    test_route_crc_vector();
    test_record_bytes_and_wire_vectors();
    test_cal1_and_flash_vectors();
    puts("test_shared_vectors C PASS");
    return 0;
}
