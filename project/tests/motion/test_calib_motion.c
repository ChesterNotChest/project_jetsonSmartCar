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

static int test_raw_and_wheel_bench(void)
{
    motion_wheel_state_t w[4];
    calibration_test_record_t test;
    calibration_state_t cal;
    const int32_t one_wheel1[4] = {0, 1, 0, 0};
    const int32_t neg_wheel3[4] = {0, 0, 0, -1};

    CHECK(setup_motion() == 0);
    CHECK(test_cmd("RAW", (const char *const[]){"1", "200", "50"}, 3U,
                   "ACCEPTED|50", NULL) == 0);
    CHECK(motion_calibration_test_active());
    for (int cycle = 0; cycle < 5; cycle++) {
        test_inject_logical(one_wheel1);
        test_step_ms(10U);
        if (cycle < 4) {
            motion_get_wheel_state(w);
            CHECK(w[1].pwm_out == 200);
            CHECK(w[0].pwm_out == 0 && w[2].pwm_out == 0 &&
                  w[3].pwm_out == 0);
        }
    }
    CHECK(!motion_calibration_test_active());
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_COMPLETED);
    CHECK(test.action == CAL_TEST_ACTION_RAW);
    CHECK(test.wheel == 1);
    CHECK(test.duration_ms == 50U);
    CHECK(test.elapsed_ms == 50U);
    CHECK(test.enc[1] == 5);
    CHECK(test.enc[0] == 0 && test.enc[2] == 0 && test.enc[3] == 0);
    CHECK(test.distance_mm == 0);
    CHECK(test.heading_delta_mdeg == 0);
    calibration_get_state(&cal);
    CHECK(cal.verified_mask == 0x02U);
    CHECK(all_outputs_low());

    /* WHEEL signed target and negative encoder counts. */
    CHECK(test_cmd("WHEEL", (const char *const[]){"3", "-100", "100"}, 3U,
                   "ACCEPTED|100", NULL) == 0);
    for (int cycle = 0; cycle < 10; cycle++) {
        test_inject_logical(neg_wheel3);
        test_step_ms(10U);
        if (cycle < 9) {
            motion_get_wheel_state(w);
            CHECK(w[3].pwm_out < 0);
            CHECK(w[0].pwm_out == 0 && w[1].pwm_out == 0 &&
                  w[2].pwm_out == 0);
            CHECK(w[3].target_mm_s == -100);
        }
    }
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_COMPLETED);
    CHECK(test.action == CAL_TEST_ACTION_WHEEL);
    CHECK(test.wheel == 3);
    CHECK(test.enc[3] == -10);
    CHECK(test.distance_mm == -2);
    calibration_get_state(&cal);
    CHECK(cal.verified_mask == 0x0AU);
    CHECK(all_outputs_low());
    return 0;
}

static int test_straight_and_turn_bench(void)
{
    motion_wheel_state_t w[4];
    calibration_test_record_t test;
    calibration_state_t cal;
    const int32_t fwd[4] = {2, 2, 2, 2};
    const int32_t ccw[4] = {-1, 1, -1, 1};

    CHECK(setup_motion() == 0);
    CHECK(test_cmd("STRAIGHT", (const char *const[]){"100", "100"}, 2U,
                   "ACCEPTED|100", NULL) == 0);
    for (int cycle = 0; cycle < 10; cycle++) {
        test_inject_logical(fwd);
        test_step_ms(10U);
        if (cycle < 9) {
            motion_get_wheel_state(w);
            for (uint32_t i = 0U; i < 4U; i++) {
                CHECK(w[i].target_mm_s == 100);
                CHECK(w[i].pwm_out >= 200);
            }
        }
    }
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_COMPLETED);
    CHECK(test.action == CAL_TEST_ACTION_STRAIGHT);
    CHECK(test.wheel == -1);
    CHECK(test.enc[0] == 20 && test.enc[1] == 20);
    CHECK(test.enc[2] == 20 && test.enc[3] == 20);
    CHECK(test.distance_mm == 4);
    calibration_get_state(&cal);
    CHECK(cal.verified_mask == 0x0FU);
    CHECK(all_outputs_low());

    CHECK(test_cmd("TURN", (const char *const[]){"20000", "100"}, 2U,
                   "ACCEPTED|100", NULL) == 0);
    for (int cycle = 0; cycle < 10; cycle++) {
        test_inject_logical(ccw);
        test_step_ms(10U);
        if (cycle < 9) {
            motion_get_wheel_state(w);
            CHECK(w[0].target_mm_s < 0);
            CHECK(w[1].target_mm_s > 0);
            CHECK(w[2].target_mm_s < 0);
            CHECK(w[3].target_mm_s > 0);
        }
    }
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_COMPLETED);
    CHECK(test.action == CAL_TEST_ACTION_TURN);
    CHECK(test.enc[0] == -10 && test.enc[1] == 10);
    CHECK(test.enc[2] == -10 && test.enc[3] == 10);
    CHECK(test.heading_delta_mdeg >= 1100 &&
          test.heading_delta_mdeg <= 1200);
    CHECK(test.distance_mm == 0);
    CHECK(all_outputs_low());
    return 0;
}

static int test_straight_distance_action(void)
{
    motion_wheel_state_t w[4];
    calibration_test_record_t test;
    calibration_state_t cal;
    const int32_t fwd[4] = {5, 5, 5, 5};

    CHECK(setup_motion() == 0);
    CHECK(test_cmd("STRAIGHT_DISTANCE",
                   (const char *const[]){"50", "100"}, 2U,
                   "ACCEPTED|3000", NULL) == 0);
    for (int cycle = 0; cycle < 50; cycle++) {
        test_inject_logical(fwd);
        test_step_ms(10U);
        if (cycle == 0) {
            motion_get_wheel_state(w);
            for (uint32_t i = 0U; i < 4U; i++) {
                CHECK(w[i].target_mm_s == 100);
            }
        }
    }
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_COMPLETED);
    CHECK(test.action == CAL_TEST_ACTION_STRAIGHT_DISTANCE);
    CHECK(test.wheel == -1);
    CHECK(test.duration_ms == 3000U);
    CHECK(test.elapsed_ms == 500U);
    CHECK(test.distance_mm >= 50 && test.distance_mm <= 52);
    CHECK(test.enc[0] == 250 && test.enc[3] == 250);
    calibration_get_state(&cal);
    CHECK(cal.verified_mask == 0x0FU);
    CHECK(all_outputs_low());
    return 0;
}

static int test_distance_timeout(void)
{
    motion_calibration_summary_t summary;
    calibration_test_record_t test;
    calibration_state_t cal;
    const int32_t pulse[4] = {1, 1, 1, 1};

    CHECK(setup_motion() == 0);
    CHECK(test_cmd("STRAIGHT_DISTANCE",
                   (const char *const[]){"50", "50"}, 2U,
                   "ACCEPTED|3000", NULL) == 0);
    for (int cycle = 0; cycle < 300; cycle++) {
        if ((cycle % 25) == 0 && cycle != 0) {
            test_inject_logical(pulse);
        }
        test_step_ms(10U);
        motion_get_calibration_summary(&summary);
        CHECK(summary.fault == MOTION_FAULT_NONE);
    }
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_FAULT);
    CHECK(test.action == CAL_TEST_ACTION_STRAIGHT_DISTANCE);
    CHECK(test.fault == MOTION_FAULT_TEST_TIMEOUT);
    CHECK(test.elapsed_ms == 3000U);
    CHECK(test.distance_mm < 50);
    CHECK(all_outputs_low());
    calibration_get_state(&cal);
    CHECK(cal.fault == MOTION_FAULT_NONE);
    CHECK(cal.calibrated == 1U);
    CHECK(cal.verified_mask == 0U);
    return 0;
}

static int test_turn_angle_actions(void)
{
    calibration_test_record_t test;
    calibration_state_t cal;
    const int32_t ccw[4] = {-1, 1, -1, 1};
    const int32_t cw[4] = {1, -1, 1, -1};

    CHECK(setup_motion() == 0);
    CHECK(test_cmd("TURN_ANGLE",
                   (const char *const[]){"90000", "20000"}, 2U,
                   "ACCEPTED|13500", NULL) == 0);
    for (int cycle = 0; cycle < 786; cycle++) {
        test_inject_logical(ccw);
        test_step_ms(10U);
    }
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_COMPLETED);
    CHECK(test.action == CAL_TEST_ACTION_TURN_ANGLE);
    CHECK(test.duration_ms == 13500U);
    CHECK(test.elapsed_ms == 7860U);
    CHECK(test.heading_delta_mdeg >= 90000 &&
          test.heading_delta_mdeg <= 91200);
    CHECK(test.enc[0] == -786 && test.enc[1] == 786);
    CHECK(test.distance_mm == 0);
    calibration_get_state(&cal);
    CHECK(cal.verified_mask == 0x0FU);
    CHECK(all_outputs_low());

    /* Negative shortest direction. */
    CHECK(test_cmd("TURN_ANGLE",
                   (const char *const[]){"-3000", "30000"}, 2U,
                   "ACCEPTED|3000", NULL) == 0);
    for (int cycle = 0; cycle < 30; cycle++) {
        test_inject_logical(cw);
        test_step_ms(10U);
    }
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_COMPLETED);
    CHECK(test.heading_delta_mdeg <= -3000 &&
          test.heading_delta_mdeg >= -3500);
    CHECK(test.enc[0] > 0 && test.enc[1] < 0);

    /* Timeout path with periodic counts to avoid WHEEL_NO_COUNT. */
    {
        const int32_t pulse[4] = {-1, 1, -1, 1};
        CHECK(test_cmd("TURN_ANGLE",
                       (const char *const[]){"3000", "5000"}, 2U,
                       "ACCEPTED|3000", NULL) == 0);
        for (int cycle = 0; cycle < 300; cycle++) {
            if ((cycle % 25) == 0 && cycle != 0) {
                test_inject_logical(pulse);
            }
            test_step_ms(10U);
        }
        calibration_get_test_record(&test);
        CHECK(test.state == CAL_TEST_STATE_FAULT);
        CHECK(test.fault == MOTION_FAULT_TEST_TIMEOUT);
        CHECK(test.heading_delta_mdeg < 3000);
        calibration_get_state(&cal);
        CHECK(cal.fault == MOTION_FAULT_NONE);
        CHECK(cal.calibrated == 1U);
        CHECK(all_outputs_low());
    }
    return 0;
}

static int test_stop_and_overrun_during_test(void)
{
    motion_calibration_summary_t summary;
    calibration_test_record_t test;
    motion_wheel_state_t w[4];

    CHECK(setup_motion() == 0);

    /* STOP aborts a running test on the next motion cycle. */
    CHECK(test_cmd("STRAIGHT", (const char *const[]){"100", "2000"}, 2U,
                   "ACCEPTED|2000", NULL) == 0);
    test_step_ms(10U);
    CHECK(!all_outputs_low());
    CHECK(test_cmd("STOP", NULL, 0U, "1", NULL) == 0);
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_ABORTED);
    CHECK(test.fault == MOTION_FAULT_STOPPED);
    test_step_ms(10U);
    CHECK(all_outputs_low());
    motion_get_calibration_summary(&summary);
    CHECK(summary.fault == MOTION_FAULT_NONE);
    CHECK(summary.calibrated);

    /* New test starts after ABORTED. CONTROL_OVERRUN latches fault. */
    CHECK(test_cmd("RAW", (const char *const[]){"0", "200", "2000"}, 3U,
                   "ACCEPTED|2000", NULL) == 0);
    test_step_ms(10U);
    test_step_ms(25U);
    test_step_ms(25U);
    motion_get_calibration_summary(&summary);
    CHECK(summary.fault == MOTION_FAULT_NONE);
    test_step_ms(25U);
    motion_get_calibration_summary(&summary);
    CHECK(summary.fault == MOTION_FAULT_CONTROL_OVERRUN);
    CHECK(!summary.calibrated);
    calibration_get_test_record(&test);
    CHECK(test.state == CAL_TEST_STATE_FAULT);
    CHECK(test.fault == MOTION_FAULT_CONTROL_OVERRUN);
    CHECK(all_outputs_low());
    motion_get_wheel_state(w);
    CHECK(w[0].pwm_out == 0);
    return 0;
}

int main(void)
{
    if (test_raw_and_wheel_bench() != 0 ||
        test_straight_and_turn_bench() != 0 ||
        test_straight_distance_action() != 0 ||
        test_distance_timeout() != 0 ||
        test_turn_angle_actions() != 0 ||
        test_stop_and_overrun_during_test() != 0) {
        return 1;
    }
    printf("test_calib_motion PASS\n");
    return 0;
}
