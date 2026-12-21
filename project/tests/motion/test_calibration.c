#include <stdio.h>
#include <string.h>

#include "calibration.h"
#include "calibration_diag.h"
#include "test_common.h"

static int g_start_calls;
static int g_stop_calls;
static int g_start_result;
static calibration_motion_request_t g_last_request;

static int fake_start(const calibration_motion_request_t *request)
{
    g_start_calls++;
    g_last_request = *request;
    return g_start_result;
}

static void fake_stop(void)
{
    g_stop_calls++;
}

static int setup_fake_backend(void)
{
    calibration_motion_backend_t backend;
    calibration_init();
    memset(&backend, 0, sizeof(backend));
    backend.start = fake_start;
    backend.stop = fake_stop;
    g_start_calls = 0;
    g_stop_calls = 0;
    g_start_result = 0;
    memset(&g_last_request, 0, sizeof(g_last_request));
    CHECK(calibration_set_motion_backend(&backend) == 0);
    return 0;
}

static int test_defaults_and_get(void)
{
    CHECK(setup_fake_backend() == 0);
    CHECK(test_cmd("GET", (const char *const[]){"STATUS"}, 1U,
                   "STATUS|0|0|0|0|NONE", NULL) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"MAP"}, 1U,
                   "MAP|1|2|3|4", NULL) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"SIGNS"}, 1U,
                   "SIGNS|1|1|1|1|1|1|1|1", NULL) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"WHEEL", "0"}, 2U,
                   "WHEEL|0|5000|200|0|0", NULL) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"TURN"}, 1U,
                   "TURN|1000|200|1000", NULL) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"LIMITS"}, 1U,
                   "LIMITS|200|4000", NULL) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"TEST"}, 1U,
                   "TEST|IDLE|NONE|-1|0|0|0|0|0|0|0|0|NONE", NULL) == 0);
    CHECK(test_cmd("CHECK", NULL, 0U, NULL, "INCOMPLETE") == 0);
    CHECK(test_cmd("RAW", (const char *const[]){"0", "200", "100"}, 3U,
                   NULL, "INCOMPLETE") == 0);
    CHECK(test_cmd("NOPE", NULL, 0U, NULL, "BAD_ACTION") == 0);
    CHECK(test_cmd("GET", (const char *const[]){"NOPE"}, 1U,
                   NULL, "BAD_ACTION") == 0);
    CHECK(test_cmd("GET", (const char *const[]){"WHEEL"}, 1U,
                   NULL, "BAD_FRAME") == 0);
    CHECK(test_cmd("GET", (const char *const[]){"WHEEL", "4"}, 2U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("RESET", NULL, 1U, NULL, "BAD_FRAME") == 0);
    CHECK(test_cmd("RESET", NULL, 0U, "0", NULL) == 0);
    return 0;
}

static int test_set_ranges_and_complete(void)
{
    const char *map_bad_dup[4] = {"1", "1", "3", "4"};
    const char *map_bad_range[4] = {"0", "2", "3", "5"};
    CHECK(setup_fake_backend() == 0);

    CHECK(test_cmd("SET_VERSION", (const char *const[]){"0"}, 1U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_VERSION", (const char *const[]){"x"}, 1U,
                   NULL, "BAD_FRAME") == 0);
    CHECK(test_cmd("SET_VERSION", (const char *const[]){"4294967295"}, 1U,
                   "4294967295|0", NULL) == 0);
    CHECK(test_cmd("SET_MAP", map_bad_dup, 4U, NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_MAP", map_bad_range, 4U, NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_MAP", (const char *const[]){"1", "2", "3"}, 3U,
                   NULL, "BAD_FRAME") == 0);
    CHECK(test_cmd("SET_SIGNS",
                   (const char *const[]){"1", "1", "1", "1",
                                         "1", "1", "1", "0"}, 8U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_SIGNS",
                   (const char *const[]){"1", "1", "1", "1",
                                         "1", "1", "1"}, 7U,
                   NULL, "BAD_FRAME") == 0);

    /* SET_WHEEL boundaries. */
    CHECK(test_cmd("SET_WHEEL",
                   (const char *const[]){"0", "99", "200", "0", "0"}, 5U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_WHEEL",
                   (const char *const[]){"0", "200001", "200", "0", "0"}, 5U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_WHEEL",
                   (const char *const[]){"0", "5000", "199", "0", "0"}, 5U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_WHEEL",
                   (const char *const[]){"0", "5000", "4001", "0", "0"}, 5U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_WHEEL",
                   (const char *const[]){"0", "5000", "200", "201", "0"}, 5U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_WHEEL",
                   (const char *const[]){"0", "5000", "200", "0", "51"}, 5U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_WHEEL",
                   (const char *const[]){"4", "5000", "200", "0", "0"}, 5U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_WHEEL",
                   (const char *const[]){"0", "100", "200", "0", "50"}, 5U,
                   "0|100|200|0|50|0", NULL) == 0);
    CHECK(test_cmd("SET_WHEEL",
                   (const char *const[]){"0", "200000", "4000", "4000", "50"},
                   5U, "0|200000|4000|4000|50|0", NULL) == 0);

    /* SET_TURN / SET_LIMITS boundaries. */
    CHECK(test_cmd("SET_TURN",
                   (const char *const[]){"799", "200", "1000"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_TURN",
                   (const char *const[]){"1201", "200", "1000"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_TURN",
                   (const char *const[]){"1000", "49", "1000"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_TURN",
                   (const char *const[]){"1000", "1001", "1000"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_TURN",
                   (const char *const[]){"1000", "200", "499"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_TURN",
                   (const char *const[]){"1000", "200", "1501"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_LIMITS",
                   (const char *const[]){"49", "4000"}, 2U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_LIMITS",
                   (const char *const[]){"201", "4000"}, 2U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_LIMITS",
                   (const char *const[]){"200", "199"}, 2U,
                   NULL, "RANGE") == 0);
    /* Existing max pwm_start=4000, so pwm_max<4000 must be rejected. */
    CHECK(test_cmd("SET_LIMITS",
                   (const char *const[]){"200", "3999"}, 2U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("SET_LIMITS",
                   (const char *const[]){"200", "4000"}, 2U,
                   "200|4000|0", NULL) == 0);

    /* Missing one wheel => incomplete; all sections => CHECK calibrates. */
    CHECK(test_load_calibration(7U) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"STATUS"}, 1U,
                   "STATUS|7|1|1|0|NONE", NULL) == 0);
    calibration_update_verified_mask(0x0AU, 0U);
    CHECK(test_cmd("CHECK", NULL, 0U, "1|1|10", NULL) == 0);
    /* SET_* clears verified_mask and calibrated; CHECK restores with mask 0. */
    CHECK(test_cmd("SET_TURN",
                   (const char *const[]){"1000", "200", "1000"}, 3U,
                   "1000|200|1000|0", NULL) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"STATUS"}, 1U,
                   "STATUS|7|1|0|0|NONE", NULL) == 0);
    CHECK(test_cmd("CHECK", NULL, 0U, "1|1|0", NULL) == 0);
    /* Reset clears everything back to uncalibrated defaults. */
    CHECK(test_cmd("RESET", NULL, 0U, "0", NULL) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"STATUS"}, 1U,
                   "STATUS|0|0|0|0|NONE", NULL) == 0);
    return 0;
}

static int test_test_actions_and_errors(void)
{
    CHECK(setup_fake_backend() == 0);
    CHECK(test_load_calibration(3U) == 0);

    CHECK(test_cmd("RAW",
                   (const char *const[]){"1", "200", "200"}, 3U,
                   "ACCEPTED|200", NULL) == 0);
    CHECK(g_start_calls == 1);
    CHECK(g_last_request.action == CAL_ACTION_RAW);
    CHECK(g_last_request.wheel == 1);
    CHECK(g_last_request.value == 200);
    CHECK(g_last_request.duration_ms == 200U);
    CHECK(test_cmd("GET", (const char *const[]){"TEST"}, 1U,
                   "TEST|RUNNING|RAW|1|200|0|0|0|0|0|0|0|NONE", NULL) == 0);
    CHECK(test_cmd("RAW",
                   (const char *const[]){"0", "200", "100"}, 3U,
                   NULL, "BUSY") == 0);
    CHECK(test_cmd("SET_VERSION", (const char *const[]){"9"}, 1U,
                   NULL, "BUSY") == 0);
    CHECK(test_cmd("RESET", NULL, 0U, NULL, "BUSY") == 0);
    CHECK(test_cmd("CLEAR_FAULT", NULL, 0U, NULL, "BUSY") == 0);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    CHECK(g_stop_calls == 1);
    CHECK(test_cmd("GET", (const char *const[]){"TEST"}, 1U,
                   "TEST|ABORTED|RAW|1|200|0|0|0|0|0|0|0|STOPPED", NULL) == 0);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);

    /* RAW range checks. */
    CHECK(test_cmd("RAW", (const char *const[]){"4", "200", "100"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("RAW", (const char *const[]){"0", "199", "100"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("RAW", (const char *const[]){"0", "4001", "100"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("RAW", (const char *const[]){"0", "200", "49"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("RAW", (const char *const[]){"0", "200", "2001"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("RAW", (const char *const[]){"0", "0", "50"}, 3U,
                   "ACCEPTED|50", NULL) == 0);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);

    /* WHEEL signed speed and ranges. */
    CHECK(test_cmd("WHEEL", (const char *const[]){"2", "-50", "100"}, 3U,
                   "ACCEPTED|100", NULL) == 0);
    CHECK(g_last_request.value == -50);
    CHECK(g_last_request.wheel == 2);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    CHECK(test_cmd("WHEEL", (const char *const[]){"0", "0", "100"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("WHEEL", (const char *const[]){"0", "49", "100"}, 3U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("WHEEL", (const char *const[]){"0", "201", "100"}, 3U,
                   NULL, "RANGE") == 0);

    CHECK(test_cmd("STRAIGHT",
                   (const char *const[]){"50", "50"}, 2U,
                   "ACCEPTED|50", NULL) == 0);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    CHECK(test_cmd("STRAIGHT",
                   (const char *const[]){"0", "50"}, 2U,
                   NULL, "RANGE") == 0);

    CHECK(test_cmd("TURN",
                   (const char *const[]){"-30000", "2000"}, 2U,
                   "ACCEPTED|2000", NULL) == 0);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    CHECK(test_cmd("TURN",
                   (const char *const[]){"4999", "100"}, 2U,
                   NULL, "RANGE") == 0);

    /* Closed-loop actions and derived timeout. */
    CHECK(test_cmd("STRAIGHT_DISTANCE",
                   (const char *const[]){"1000", "100"}, 2U,
                   "ACCEPTED|30000", NULL) == 0);
    CHECK(g_last_request.action == CAL_ACTION_STRAIGHT_DISTANCE);
    CHECK(g_last_request.value == 1000);
    CHECK(g_last_request.speed_mm_s == 100);
    CHECK(g_last_request.duration_ms == 30000U);
    CHECK(test_cmd("STRAIGHT_DISTANCE",
                   (const char *const[]){"50", "200"}, 2U,
                   NULL, "BUSY") == 0);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    CHECK(test_cmd("STRAIGHT_DISTANCE",
                   (const char *const[]){"50", "200"}, 2U,
                   "ACCEPTED|3000", NULL) == 0);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    CHECK(test_cmd("STRAIGHT_DISTANCE",
                   (const char *const[]){"49", "100"}, 2U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("STRAIGHT_DISTANCE",
                   (const char *const[]){"1001", "100"}, 2U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("TURN_ANGLE",
                   (const char *const[]){"90000", "20000"}, 2U,
                   "ACCEPTED|13500", NULL) == 0);
    CHECK(g_last_request.action == CAL_ACTION_TURN_ANGLE);
    CHECK(g_last_request.value == 90000);
    CHECK(g_last_request.speed_mm_s == 20000);
    CHECK(g_last_request.duration_ms == 13500U);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    CHECK(test_cmd("TURN_ANGLE",
                   (const char *const[]){"-45000", "15000"}, 2U,
                   "ACCEPTED|9000", NULL) == 0);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    CHECK(test_cmd("TURN_ANGLE",
                   (const char *const[]){"3000", "30000"}, 2U,
                   "ACCEPTED|3000", NULL) == 0);
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    CHECK(test_cmd("TURN_ANGLE",
                   (const char *const[]){"2999", "20000"}, 2U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("TURN_ANGLE",
                   (const char *const[]){"180001", "20000"}, 2U,
                   NULL, "RANGE") == 0);
    CHECK(test_cmd("TURN_ANGLE",
                   (const char *const[]){"90000", "4999"}, 2U,
                   NULL, "RANGE") == 0);

    /* Backend busy / fault mapping. */
    g_start_result = 1;
    CHECK(test_cmd("STRAIGHT",
                   (const char *const[]){"100", "100"}, 2U,
                   NULL, "BUSY") == 0);
    g_start_result = 2;
    CHECK(test_cmd("STRAIGHT",
                   (const char *const[]){"100", "100"}, 2U,
                   NULL, "FAULT") == 0);
    g_start_result = 0;

    /* Fault latch, clear, and CHECK restore. */
    calibration_set_fault(MOTION_FAULT_WHEEL_NO_COUNT);
    CHECK(test_cmd("GET", (const char *const[]){"STATUS"}, 1U,
                   "STATUS|3|1|0|0|WHEEL_NO_COUNT", NULL) == 0);
    CHECK(test_cmd("STRAIGHT",
                   (const char *const[]){"100", "100"}, 2U,
                   NULL, "FAULT") == 0);
    CHECK(test_cmd("CLEAR_FAULT", NULL, 0U, "0", NULL) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"STATUS"}, 1U,
                   "STATUS|3|1|0|0|NONE", NULL) == 0);
    CHECK(test_cmd("CHECK", NULL, 0U, "1|1|0", NULL) == 0);
    return 0;
}

static int test_blob_roundtrip(void)
{
    uint8_t blob[CALIBRATION_BLOB_MAX_BYTES];
    calibration_state_t before;
    calibration_state_t after;
    calibration_state_t bad;
    size_t len = 0;

    CHECK(setup_fake_backend() == 0);
    CHECK(test_load_calibration(11U) == 0);
    calibration_update_verified_mask(0x0AU, 0U);
    CHECK(calibration_export_state(&before) == 0);
    before.test.state = CAL_TEST_STATE_COMPLETED;
    before.test.action = CAL_TEST_ACTION_STRAIGHT_DISTANCE;
    before.test.wheel = -1;
    before.test.duration_ms = 3000;
    before.test.elapsed_ms = 1234;
    before.test.enc[0] = 10;
    before.test.enc[1] = 11;
    before.test.enc[2] = 12;
    before.test.enc[3] = 13;
    before.test.distance_mm = 999;
    before.test.heading_delta_mdeg = 0;
    CHECK(calibration_import_state(&before) == 0);

    CHECK(calibration_blob_size() == 126U);
    CHECK(calibration_export_blob(blob, sizeof(blob), &len) == 0);
    CHECK(len == 126U);
    CHECK(blob[0] == 0x43U && blob[1] == 0x41U &&
          blob[2] == 0x4CU && blob[3] == 0x31U);

    CHECK(test_cmd("RESET", NULL, 0U, "0", NULL) == 0);
    CHECK(calibration_import_blob(blob, len) == 0);
    CHECK(calibration_export_state(&after) == 0);
    CHECK(memcmp(&before, &after, sizeof(before)) == 0);
    CHECK(test_cmd("GET", (const char *const[]){"STATUS"}, 1U,
                   "STATUS|11|1|1|10|NONE", NULL) == 0);
    CHECK(test_cmd("CHECK", NULL, 0U, "1|1|10", NULL) == 0);

    /* Corrupted magic/length/CRC/state are rejected atomically. */
    bad = before;
    bad.wheel_map[0] = 1;
    bad.wheel_map[1] = 1;
    CHECK(calibration_import_state(&bad) != 0);
    blob[0] ^= 0xFFU;
    CHECK(calibration_import_blob(blob, len) != 0);
    blob[0] ^= 0xFFU;
    blob[len - 1U] ^= 0x01U;
    CHECK(calibration_import_blob(blob, len) != 0);
    blob[len - 1U] ^= 0x01U;
    CHECK(calibration_import_blob(blob, len - 1U) != 0);

    /* RUNNING test is sanitized to IDLE on import; fault suppresses cal. */
    before.test.state = CAL_TEST_STATE_RUNNING;
    before.test.action = CAL_TEST_ACTION_RAW;
    before.test.wheel = 0;
    before.fault = MOTION_FAULT_CONTROL_OVERRUN;
    before.calibrated = 0;
    before.verified_mask = 0;
    CHECK(calibration_import_state(&before) == 0);
    CHECK(calibration_export_state(&after) == 0);
    CHECK(after.test.state == CAL_TEST_STATE_IDLE);
    CHECK(after.test.action == CAL_TEST_ACTION_NONE);
    CHECK(after.test.wheel == -1);
    CHECK(after.fault == MOTION_FAULT_CONTROL_OVERRUN);
    CHECK(after.calibrated == 0U);
    return 0;
}

static int test_command_lock_discipline(void)
{
    setup_fake_backend();
    CHECK(test_load_calibration(4U) == 0);

    stub_lock_reset_counters();
    CHECK(test_cmd("GET", (const char *const[]){"STATUS"}, 1U,
                   "STATUS|4|1|1|0|NONE", NULL) == 0);
    CHECK(stub_lock_max_depth() == 1U);
    CHECK(stub_lock_depth() == 0U);

    stub_lock_reset_counters();
    CHECK(test_cmd("RAW", (const char *const[]){"0", "200", "500"}, 3U,
                   "ACCEPTED|500", NULL) == 0);
    CHECK(stub_lock_max_depth() == 1U);
    CHECK(stub_lock_depth() == 0U);

    stub_lock_reset_counters();
    CHECK(test_cmd("GET", (const char *const[]){"TEST"}, 1U,
                   "TEST|RUNNING|RAW|0|500|0|0|0|0|0|0|0|NONE", NULL) == 0);
    CHECK(stub_lock_max_depth() == 1U);
    CHECK(stub_lock_depth() == 0U);

    stub_lock_reset_counters();
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    CHECK(stub_lock_max_depth() == 1U);
    CHECK(stub_lock_depth() == 0U);
    return 0;
}

static int test_calibration_init_keeps_backend(void)
{
    setup_fake_backend();
    calibration_init();
    CHECK(test_load_calibration(2U) == 0);
    CHECK(test_cmd("RAW", (const char *const[]){"0", "200", "100"}, 3U,
                   "ACCEPTED|100", NULL) == 0);
    CHECK(g_start_calls == 1);
    return 0;
}

static int g_diag_dispatch_calls;
static char g_diag_dispatch_action[32];

static int fake_diag_dispatcher(const char *action_name,
                                const char *const *args, uint32_t arg_count,
                                calibration_result_t *result)
{
    (void)args;
    (void)arg_count;
    g_diag_dispatch_calls++;
    memset(result, 0, sizeof(*result));
    strncpy(result->action_name, action_name, sizeof(result->action_name) - 1U);
    strncpy(g_diag_dispatch_action, action_name,
            sizeof(g_diag_dispatch_action) - 1U);
    if (strcmp(action_name, "SAVE") == 0) {
        result->ok = true;
        strcpy(result->payload, "7|1");
        return 0;
    }
    if (strcmp(action_name, "LOAD") == 0) {
        result->ok = false;
        strcpy(result->error_code, "PERSIST_EMPTY");
        return -1;
    }
    if (strcmp(action_name, "DEFAULTS") == 0) {
        result->ok = true;
        strcpy(result->payload, "0");
        return 0;
    }
    if (strcmp(action_name, "DIAG") == 0) {
        result->ok = true;
        strcpy(result->payload,
               "1|126|7|0|1234ABCD|1|0|3|1|1|0|NONE");
        return 0;
    }
    result->ok = false;
    strcpy(result->error_code, "BAD_ACTION");
    return -1;
}

static int test_diag_persistence_dispatcher(void)
{
    char response[384];
    const char *extra[1] = {"extra"};

    setup_fake_backend();
    CHECK(test_load_calibration(3U) == 0);
    g_diag_dispatch_calls = 0;
    g_diag_dispatch_action[0] = '\0';
    calibration_diag_set_dispatcher(fake_diag_dispatcher);
    CHECK(calibration_diag_get_dispatcher() == fake_diag_dispatcher);

    CHECK(calibration_diag_execute("SAVE", NULL, 0U, response,
                                   sizeof(response)) == 0);
    CHECK(strcmp(response, "OK|CALIBRATE|SAVE|7|1") == 0);
    CHECK(calibration_diag_execute("LOAD", NULL, 0U, response,
                                   sizeof(response)) < 0);
    CHECK(strcmp(response, "ERR|CALIBRATE|PERSIST_EMPTY") == 0);
    CHECK(calibration_diag_execute("DEFAULTS", NULL, 0U, response,
                                   sizeof(response)) == 0);
    CHECK(strcmp(response, "OK|CALIBRATE|DEFAULTS|0") == 0);
    CHECK(calibration_diag_execute("DIAG", NULL, 0U, response,
                                   sizeof(response)) == 0);
    CHECK(strcmp(response,
                 "OK|CALIBRATE|DIAG|1|126|7|0|1234ABCD|1|0|3|1|1|0|NONE") == 0);
    CHECK(g_diag_dispatch_calls == 4);
    CHECK(strcmp(g_diag_dispatch_action, "DIAG") == 0);

    /* Zero-argument persistence actions reject extra fields before dispatch. */
    CHECK(calibration_diag_execute("SAVE", extra, 1U, response,
                                   sizeof(response)) < 0);
    CHECK(strcmp(response, "ERR|CALIBRATE|BAD_FRAME") == 0);
    CHECK(calibration_diag_execute("LOAD", extra, 1U, response,
                                   sizeof(response)) < 0);
    CHECK(strcmp(response, "ERR|CALIBRATE|BAD_FRAME") == 0);
    CHECK(calibration_diag_execute("DEFAULTS", extra, 1U, response,
                                   sizeof(response)) < 0);
    CHECK(strcmp(response, "ERR|CALIBRATE|BAD_FRAME") == 0);
    CHECK(calibration_diag_execute("DIAG", extra, 1U, response,
                                   sizeof(response)) < 0);
    CHECK(strcmp(response, "ERR|CALIBRATE|BAD_FRAME") == 0);
    CHECK(g_diag_dispatch_calls == 4);

    calibration_diag_set_dispatcher(NULL);
    CHECK(calibration_diag_get_dispatcher() == NULL);
    /* Motion-only link has no persistence backend: standard action works,
     * SAVE falls back to BAD_ACTION unless a dispatcher/platform is linked. */
    CHECK(calibration_diag_execute("GET", (const char *const[]){"STATUS"}, 1U,
                                   response, sizeof(response)) == 0);
    CHECK(strcmp(response,
                 "OK|CALIBRATE|GET|STATUS|3|1|1|0|NONE") == 0);
    CHECK(calibration_diag_execute("SAVE", NULL, 0U, response,
                                   sizeof(response)) < 0);
    CHECK(strcmp(response, "ERR|CALIBRATE|BAD_ACTION") == 0);
    return 0;
}

static int test_diag_format(void)
{
    char response[384];
    CHECK(setup_fake_backend() == 0);
    CHECK(test_load_calibration(5U) == 0);
    CHECK(calibration_diag_execute("GET", (const char *const[]){"STATUS"}, 1U,
                                   response, sizeof(response)) == 0);
    CHECK(strcmp(response, "OK|CALIBRATE|GET|STATUS|5|1|1|0|NONE") == 0);
    CHECK(calibration_diag_execute("SET_WHEEL",
                                   (const char *const[]){"0", "1"}, 2U,
                                   response, sizeof(response)) < 0);
    CHECK(strcmp(response, "ERR|CALIBRATE|BAD_FRAME") == 0);
    CHECK(calibration_diag_execute("NOPE", NULL, 0U,
                                   response, sizeof(response)) < 0);
    CHECK(strcmp(response, "ERR|CALIBRATE|BAD_ACTION") == 0);
    return 0;
}

int main(void)
{
    if (test_defaults_and_get() != 0 ||
        test_set_ranges_and_complete() != 0 ||
        test_test_actions_and_errors() != 0 ||
        test_blob_roundtrip() != 0 ||
        test_calibration_init_keeps_backend() != 0 ||
        test_command_lock_discipline() != 0 ||
        test_diag_persistence_dispatcher() != 0 ||
        test_diag_format() != 0) {
        return 1;
    }
    printf("test_calibration PASS\n");
    return 0;
}
