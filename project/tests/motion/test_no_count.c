#include <stdio.h>

#include "motion_control.h"
#include "motion_stubs.h"
#include "test_common.h"

static int setup_motion(void)
{
    stub_motion_reset_all();
    stub_os_set_tick_hz(1000U);
    stub_os_set_tick(0U);
    if (motion_control_init() != 0) {
        return 1;
    }
    if (test_load_calibration(1U) != 0) {
        return 1;
    }
    test_step_ms(0U);
    return 0;
}

static int all_outputs_low(void)
{
    motion_wheel_state_t w[4];
    uint32_t i;
    motion_get_wheel_state(w);
    for (i = 0U; i < 4U; i++) {
        if (w[i].pwm_out != 0 || w[i].physical_pwm != 0) {
            return 0;
        }
    }
    return 1;
}

static int test_exact_500ms_stop_and_recover(void)
{
    motion_wheel_state_t w[4];
    motion_calibration_summary_t summary;
    const char *wheel_args[3] = {"0", "-200", "100"};
    const char *clear_args[1] = {"STATUS"};
    calibration_state_t cal;

    CHECK(setup_motion() == 0);
    motion_cmd_straight(100, 90000);
    for (int i = 0; i < 49; i++) {
        test_step_ms(10U);
        motion_get_calibration_summary(&summary);
        CHECK(summary.fault == MOTION_FAULT_NONE);
    }
    motion_get_wheel_state(w);
    CHECK(w[0].nonzero_request_ms == 490U);
    CHECK(w[0].pwm_out >= 200);

    test_step_ms(10U);
    motion_get_calibration_summary(&summary);
    CHECK(summary.fault == MOTION_FAULT_WHEEL_NO_COUNT);
    CHECK(!summary.calibrated);
    CHECK(all_outputs_low());
    motion_get_wheel_state(w);
    CHECK(w[0].no_count != 0U);
    CHECK(w[0].target_mm_s == 0);
    CHECK(w[0].pwm_out == 0);
    CHECK(w[0].nonzero_request == 0U);

    calibration_get_state(&cal);
    CHECK(cal.fault == MOTION_FAULT_WHEEL_NO_COUNT);
    CHECK(cal.calibrated == 0U);
    CHECK(cal.verified_mask == 0U);

    /* Latched fault blocks calibration motion and keeps outputs off. */
    CHECK(test_cmd("GET", clear_args, 1U,
                   "STATUS|1|1|0|0|WHEEL_NO_COUNT", NULL) == 0);
    CHECK(test_cmd("RAW", wheel_args, 3U, NULL, "FAULT") == 0);
    motion_cmd_straight(100, 90000);
    test_step_ms(10U);
    CHECK(all_outputs_low());

    CHECK(test_cmd("CLEAR_FAULT", NULL, 0U, "0", NULL) == 0);
    CHECK(test_cmd("CHECK", NULL, 0U, "1|1|0", NULL) == 0);
    motion_get_calibration_summary(&summary);
    CHECK(summary.fault == MOTION_FAULT_NONE);
    CHECK(summary.calibrated);
    motion_cmd_straight(100, 90000);
    test_step_ms(10U);
    CHECK(!all_outputs_low());
    motion_cmd_stop();
    test_step_ms(10U);
    return 0;
}

static int test_alternating_counts_do_not_fault(void)
{
    motion_calibration_summary_t summary;
    const int32_t one[4] = {1, 1, 1, 1};

    CHECK(setup_motion() == 0);
    motion_cmd_straight(100, 90000);
    for (int i = 0; i < 120; i++) {
        if ((i % 2) == 1) {
            test_inject_logical(one);
        }
        test_step_ms(10U);
        motion_get_calibration_summary(&summary);
        CHECK(summary.fault == MOTION_FAULT_NONE);
    }
    CHECK(!all_outputs_low());
    motion_cmd_stop();
    test_step_ms(10U);
    return 0;
}

static int set_all_deadzone(int32_t deadzone)
{
    char d[16];
    uint32_t i;
    (void)snprintf(d, sizeof(d), "%ld", (long)deadzone);
    for (i = 0U; i < 4U; i++) {
        char w[8];
        const char *args[5];
        (void)snprintf(w, sizeof(w), "%lu", (unsigned long)i);
        args[0] = w;
        args[1] = "5000";
        args[2] = "200";
        args[3] = "0";
        args[4] = d;
        if (test_cmd_ok("SET_WHEEL", args, 5U) != 0) {
            return 1;
        }
    }
    return 0;
}

static int test_deadzone_clears_timer(void)
{
    motion_calibration_summary_t summary;
    motion_wheel_state_t w[4];
    uint32_t i;

    CHECK(setup_motion() == 0);
    CHECK(set_all_deadzone(20) == 0);
    motion_cmd_straight(10, 90000);
    for (int cycle = 0; cycle < 100; cycle++) {
        test_step_ms(10U);
        motion_get_calibration_summary(&summary);
        CHECK(summary.fault == MOTION_FAULT_NONE);
    }
    motion_get_wheel_state(w);
    for (i = 0U; i < 4U; i++) {
        CHECK(w[i].nonzero_request_ms == 0U);
        CHECK(w[i].pwm_out == 0);
    }
    CHECK(all_outputs_low());
    return 0;
}

static int test_raw_zero_and_nonzero(void)
{
    motion_calibration_summary_t summary;
    calibration_test_record_t test;

    CHECK(setup_motion() == 0);

    /* RAW pulse 0 is a valid zero request: no WHEEL_NO_COUNT. */
    CHECK(test_cmd("RAW", (const char *const[]){"0", "0", "500"}, 3U,
                   "ACCEPTED|500", NULL) == 0);
    for (int cycle = 0; cycle < 60; cycle++) {
        test_step_ms(10U);
        motion_get_calibration_summary(&summary);
        CHECK(summary.fault == MOTION_FAULT_NONE);
    }
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_COMPLETED);
    CHECK(test.fault == MOTION_FAULT_NONE);

    /* RAW nonzero pulse with zero counts faults at 500 ms. */
    CHECK(test_cmd("RAW", (const char *const[]){"2", "200", "1000"}, 3U,
                   "ACCEPTED|1000", NULL) == 0);
    for (int cycle = 0; cycle < 49; cycle++) {
        test_step_ms(10U);
        motion_get_calibration_summary(&summary);
        CHECK(summary.fault == MOTION_FAULT_NONE);
    }
    test_step_ms(10U);
    motion_get_calibration_summary(&summary);
    CHECK(summary.fault == MOTION_FAULT_WHEEL_NO_COUNT);
    CHECK(!summary.calibrated);
    CHECK(all_outputs_low());
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_FAULT);
    CHECK(test.fault == MOTION_FAULT_WHEEL_NO_COUNT);
    CHECK(test.wheel == 2);
    CHECK(test.action == CAL_TEST_ACTION_RAW);
    return 0;
}

int main(void)
{
    if (test_exact_500ms_stop_and_recover() != 0 ||
        test_alternating_counts_do_not_fault() != 0 ||
        test_deadzone_clears_timer() != 0 ||
        test_raw_zero_and_nonzero() != 0) {
        return 1;
    }
    printf("test_no_count PASS\n");
    return 0;
}
