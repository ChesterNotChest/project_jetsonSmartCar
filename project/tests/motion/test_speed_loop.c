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

static int all_outputs_low(void)
{
    motion_wheel_state_t w[4];
    uint32_t i;
    motion_get_wheel_state(w);
    for (i = 0U; i < 4U; i++) {
        if (w[i].pwm_out != 0 || w[i].physical_pwm != 0 ||
            w[i].target_mm_s != 0) {
            return 0;
        }
    }
    return 1;
}

static int test_straight_clamp_and_stop(void)
{
    motion_wheel_state_t w[4];
    motion_calibration_summary_t summary;
    uint32_t i;

    CHECK(setup_motion() == 0);
    motion_get_calibration_summary(&summary);
    CHECK(summary.calibrated);
    CHECK(summary.max_speed_mm_s == 200);

    motion_cmd_straight(500, 90000);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    for (i = 0U; i < 4U; i++) {
        CHECK(w[i].target_mm_s == 200);
        CHECK(w[i].pwm_out >= 200);
        CHECK(w[i].pwm_out <= 4000);
        CHECK(w[i].nonzero_request == 1U);
        CHECK(w[i].mapped_channel == i);
    }
    CHECK(!all_outputs_low());

    motion_cmd_straight(100, 90000);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    for (i = 0U; i < 4U; i++) {
        CHECK(w[i].target_mm_s == 100);
        CHECK(w[i].pwm_out >= 200);
        CHECK(w[i].pwm_out <= 4000);
    }

    motion_cmd_stop();
    test_step_ms(10U);
    CHECK(all_outputs_low());
    return 0;
}

static int test_turn_geometry_and_stop(void)
{
    motion_wheel_state_t w[4];

    CHECK(setup_motion() == 0);
    motion_cmd_turn(20000);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    CHECK(w[0].target_mm_s < 0);
    CHECK(w[1].target_mm_s > 0);
    CHECK(w[2].target_mm_s < 0);
    CHECK(w[3].target_mm_s > 0);
    CHECK(w[0].target_mm_s == w[2].target_mm_s);
    CHECK(w[1].target_mm_s == w[3].target_mm_s);
    CHECK(w[1].target_mm_s == -w[0].target_mm_s);
    CHECK(w[1].target_mm_s >= 34 && w[1].target_mm_s <= 35);
    for (uint32_t i = 0U; i < 4U; i++) {
        int32_t mag = w[i].pwm_out < 0 ? -w[i].pwm_out : w[i].pwm_out;
        CHECK(mag >= 200 && mag <= 4000);
        if (w[i].target_mm_s > 0) {
            CHECK(w[i].pwm_out > 0);
        } else {
            CHECK(w[i].pwm_out < 0);
        }
    }

    motion_cmd_turn(-20000);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    CHECK(w[0].target_mm_s > 0);
    CHECK(w[1].target_mm_s < 0);
    CHECK(w[2].target_mm_s > 0);
    CHECK(w[3].target_mm_s < 0);

    motion_cmd_turn(0);
    test_step_ms(10U);
    CHECK(all_outputs_low());
    return 0;
}

static int test_heading_correction_limit(void)
{
    motion_wheel_state_t w[4];

    CHECK(setup_motion() == 0);
    /* 100 mm/s, heading error +100 deg -> correction clamped to 30 mm/s. */
    motion_pose_reset(0, 0, 90000);
    motion_cmd_straight(100, 190000);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    CHECK(w[0].target_mm_s == 70);
    CHECK(w[1].target_mm_s == 130);
    CHECK(w[2].target_mm_s == 70);
    CHECK(w[3].target_mm_s == 130);

    /* 50 mm/s -> 30% limit = 15 mm/s. */
    motion_cmd_straight(50, 100000);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    CHECK(w[0].target_mm_s == 35);
    CHECK(w[1].target_mm_s == 65);

    /* Wrap-around error: 90 deg -> 350 deg is -100 deg. */
    motion_pose_reset(0, 0, 90000);
    motion_cmd_straight(100, 350000);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    CHECK(w[0].target_mm_s == 130);
    CHECK(w[1].target_mm_s == 70);

    motion_cmd_stop();
    test_step_ms(10U);
    CHECK(all_outputs_low());
    return 0;
}

static int test_speed_deadzone(void)
{
    motion_wheel_state_t w[4];
    uint32_t i;

    CHECK(setup_motion() == 0);
    CHECK(set_all_deadzone(20) == 0);
    motion_cmd_straight(15, 90000);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    for (i = 0U; i < 4U; i++) {
        CHECK(w[i].target_mm_s == 0);
        CHECK(w[i].pwm_out == 0);
        CHECK(w[i].nonzero_request == 0U);
    }
    CHECK(all_outputs_low());

    motion_cmd_straight(50, 90000);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    for (i = 0U; i < 4U; i++) {
        CHECK(w[i].target_mm_s == 50);
        CHECK(w[i].pwm_out >= 200);
    }
    motion_cmd_stop();
    test_step_ms(10U);
    return 0;
}

static int test_closed_loop_step_response(void)
{
    motion_wheel_state_t w[4];
    double plant_speed[4] = {0, 0, 0, 0};
    const double dt = 0.01;

    CHECK(setup_motion() == 0);
    motion_cmd_straight(100, 90000);
    test_step_ms(10U); /* first cycle establishes drive */
    for (int cycle = 0; cycle < 300; cycle++) {
        int32_t counts[4];
        motion_get_wheel_state(w);
        for (uint32_t i = 0U; i < 4U; i++) {
            double target_speed =
                (double)w[i].physical_pwm * 0.1; /* 4000 -> 400 mm/s */
            plant_speed[i] += (target_speed - plant_speed[i]) *
                              (dt / 0.05);
            counts[i] = (int32_t)(plant_speed[i] * (double)dt *
                                  5000.0 / 1000.0);
        }
        test_inject_logical(counts);
        test_step_ms(10U);
    }
    motion_get_wheel_state(w);
    for (uint32_t i = 0U; i < 4U; i++) {
        CHECK(w[i].target_mm_s == 100);
        CHECK(w[i].speed_mm_s >= 80 && w[i].speed_mm_s <= 120);
        CHECK(w[i].pwm_out >= 200 && w[i].pwm_out <= 4000);
    }
    motion_cmd_stop();
    test_step_ms(10U);
    return 0;
}

static int test_small_delta_variable_dt_feedback(void)
{
    motion_wheel_state_t w[4];
    int32_t counts[4] = {1, 1, 1, 1};

    CHECK(setup_motion() == 0);
    motion_cmd_stop();
    test_inject_logical(counts);
    stub_os_advance_ticks(25U);
    motion_control_step();
    motion_get_wheel_state(w);
    for (uint32_t i = 0U; i < 4U; i++) {
        /* 1 count / 25 ms at 5000 counts/m = 8 mm/s. */
        CHECK(w[i].speed_mm_s == 8);
        CHECK(w[i].encoder_delta == 1);
    }
    test_inject_logical(counts);
    stub_os_advance_ticks(8U);
    motion_control_step();
    motion_get_wheel_state(w);
    for (uint32_t i = 0U; i < 4U; i++) {
        /* 1 count / 8 ms at 5000 counts/m = 25 mm/s. */
        CHECK(w[i].speed_mm_s == 25);
    }
    return 0;
}

static int test_stop_coast_and_settle_threshold(void)
{
    motion_wheel_state_t w[4];
    motion_calibration_summary_t summary;
    const int32_t coast_one_count[4] = {1, 1, 1, 1};

    CHECK(setup_motion() == 0);
    motion_get_calibration_summary(&summary);
    CHECK(summary.settle_speed_threshold_mm_s ==
          MOTION_SETTLE_SPEED_THRESHOLD_MM_S);
    CHECK(summary.settle_speed_threshold_mm_s == 10);

    motion_cmd_straight(100, 90000);
    test_step_ms(10U);
    CHECK(!all_outputs_low());
    motion_cmd_stop();
    test_step_ms(10U);
    CHECK(all_outputs_low());

    /* Coasting counts are still reported as estimated speed while PWM=0. */
    test_inject_logical(coast_one_count);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    for (uint32_t i = 0U; i < 4U; i++) {
        CHECK(w[i].pwm_out == 0);
        CHECK(w[i].target_mm_s == 0);
        CHECK(w[i].speed_mm_s == 20);
        CHECK(w[i].speed_mm_s > summary.settle_speed_threshold_mm_s);
    }
    test_step_ms(10U);
    motion_get_wheel_state(w);
    for (uint32_t i = 0U; i < 4U; i++) {
        CHECK(w[i].speed_mm_s == 0);
        CHECK(w[i].speed_mm_s <= summary.settle_speed_threshold_mm_s);
    }
    return 0;
}

static int test_low_speed_breakaway(void)
{
    motion_wheel_state_t w[4];
    const int32_t moving[4] = {-2, 2, -2, 2};
    const int32_t partial[4] = {-2, 2, 0, 2};
    motion_calibration_summary_t summary;
    int first_motion = 0;
    CHECK(setup_motion() == 0);
    motion_cmd_turn(20000);
    /* Test plant: static friction holds the wheels until PWM reaches 1900. */
    for (int ms = 10; ms <= 500; ms += 10) {
        test_step_ms(10U);
        motion_get_wheel_state(w);
        if (w[1].pwm_out >= 1900) {
            first_motion = ms;
            break;
        }
    }
    printf("20 deg/s breakaway at %d ms (0 = stalled)\n", first_motion);
    CHECK(first_motion > 80 && first_motion <= 280);
    CHECK(w[0].pwm_out <= -1900 && w[1].pwm_out <= 2200);
    test_inject_logical(partial);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    CHECK(w[1].pwm_out < 1900 && w[1].nonzero_request_ms == 0U);
    CHECK(w[2].pwm_out <= -1900 && w[2].nonzero_request_ms > 0U);
    test_inject_logical(moving);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    CHECK(w[2].pwm_out > -1900 && w[2].nonzero_request_ms == 0U);
    motion_cmd_turn(-20000);
    test_step_ms(10U);
    motion_get_wheel_state(w);
    CHECK(w[0].pwm_out > 850 && w[1].pwm_out < -850);
    motion_cmd_stop();
    test_step_ms(10U);
    CHECK(all_outputs_low());

    CHECK(setup_motion() == 0);
    motion_cmd_turn(20000);
    for (int i = 0; i < 50; i++) {
        test_inject_logical(partial);
        test_step_ms(10U);
        motion_get_calibration_summary(&summary);
        if (i < 49) {
            CHECK(summary.fault == MOTION_FAULT_NONE);
        }
    }
    CHECK(summary.fault == MOTION_FAULT_WHEEL_NO_COUNT);
    CHECK(all_outputs_low());
    motion_get_wheel_state(w);
    CHECK(w[2].no_count && !w[0].no_count && !w[1].no_count && !w[3].no_count);
    return 0;
}

int main(void)
{
    if (test_low_speed_breakaway() != 0 ||
        test_straight_clamp_and_stop() != 0 ||
        test_turn_geometry_and_stop() != 0 ||
        test_heading_correction_limit() != 0 ||
        test_speed_deadzone() != 0 ||
        test_closed_loop_step_response() != 0 ||
        test_small_delta_variable_dt_feedback() != 0 ||
        test_stop_coast_and_settle_threshold() != 0) {
        return 1;
    }
    printf("test_speed_loop PASS\n");
    return 0;
}
