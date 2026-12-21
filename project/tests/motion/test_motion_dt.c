#include <stdio.h>

#include "motion_control.h"
#include "motion_stubs.h"
#include "test_common.h"

static int setup_motion(uint32_t tick_hz, uint32_t start_tick)
{
    stub_motion_reset_all();
    stub_os_set_tick_hz(tick_hz);
    stub_os_set_tick(start_tick);
    if (motion_control_init() != 0) {
        fprintf(stderr, "motion_control_init failed\n");
        return 1;
    }
    if (test_load_calibration(1U) != 0) {
        fprintf(stderr, "load calibration failed\n");
        return 1;
    }
    test_step_ms(0U); /* establish the first tick baseline */
    return 0;
}

static int all_motor_outputs_low(void)
{
    tmr_channel_select_type ch[] = {
        TMR_SELECT_CHANNEL_1, TMR_SELECT_CHANNEL_2,
        TMR_SELECT_CHANNEL_3, TMR_SELECT_CHANNEL_4,
    };
    uint32_t i;
    for (i = 0U; i < 4U; i++) {
        if (stub_tmr_channel_value(TMR2, ch[i]) != 0U) {
            return 0;
        }
    }
    if (stub_tmr_channel_value(TMR4, TMR_SELECT_CHANNEL_3) != 0U ||
        stub_tmr_channel_value(TMR4, TMR_SELECT_CHANNEL_4) != 0U ||
        stub_tmr_channel_value(TMR9, TMR_SELECT_CHANNEL_1) != 0U ||
        stub_tmr_channel_value(TMR9, TMR_SELECT_CHANNEL_2) != 0U) {
        return 0;
    }
    return 1;
}

static int test_variable_dt_and_max(void)
{
    motion_dt_stats_t stats;
    CHECK(setup_motion(1000U, 100U) == 0);
    motion_reset_dt_stats();
    test_step_ms(8U);
    motion_get_dt_stats(&stats);
    CHECK(stats.last_dt_ms == 8U);
    CHECK(stats.last_dt_us == 8000U);
    CHECK(stats.max_control_interval_us == 8000U);
    CHECK(stats.consecutive_overruns == 0U);

    test_step_ms(15U);
    motion_get_dt_stats(&stats);
    CHECK(stats.last_dt_ms == 15U);
    CHECK(stats.last_dt_us == 15000U);
    CHECK(stats.max_control_interval_us == 15000U);

    test_step_ms(25U);
    motion_get_dt_stats(&stats);
    CHECK(stats.last_dt_ms == 25U);
    CHECK(stats.last_dt_us == 25000U);
    CHECK(stats.max_control_interval_us == 25000U);
    CHECK(stats.max_control_interval_ms == 25U);
    CHECK(stats.consecutive_overruns == 1U);

    test_step_ms(10U);
    motion_get_dt_stats(&stats);
    CHECK(stats.last_dt_ms == 10U);
    CHECK(stats.consecutive_overruns == 0U);
    CHECK(stats.max_control_interval_us == 25000U);
    CHECK(stats.cycle_count == 4U);
    return 0;
}

static int test_non_1000hz_and_wrap(void)
{
    motion_dt_stats_t stats;
    CHECK(setup_motion(2000U, 10U) == 0);
    motion_reset_dt_stats();

    test_advance_ticks(16U); /* 8 ms at 2000 Hz */
    motion_control_step();
    motion_get_dt_stats(&stats);
    CHECK(stats.last_dt_ms == 8U);
    CHECK(stats.last_dt_us == 8000U);

    test_advance_ticks(30U); /* 15 ms */
    motion_control_step();
    motion_get_dt_stats(&stats);
    CHECK(stats.last_dt_ms == 15U);
    CHECK(stats.last_dt_us == 15000U);

    test_advance_ticks(50U); /* 25 ms */
    motion_control_step();
    motion_get_dt_stats(&stats);
    CHECK(stats.last_dt_ms == 25U);
    CHECK(stats.last_dt_us == 25000U);
    CHECK(stats.max_control_interval_us == 25000U);

    /* Tick counter wrap: 0xFFFFFFF8 -> 2 is 10 ticks = 10 ms. */
    CHECK(setup_motion(1000U, 0xFFFFFFF8U) == 0);
    motion_reset_dt_stats();
    stub_os_set_tick(2U);
    motion_control_step();
    motion_get_dt_stats(&stats);
    CHECK(stats.last_tick_delta == 10U);
    CHECK(stats.last_dt_ms == 10U);
    CHECK(stats.last_dt_us == 10000U);
    return 0;
}

static int test_two_overruns_reset_by_normal(void)
{
    motion_dt_stats_t stats;
    motion_calibration_summary_t summary;
    CHECK(setup_motion(1000U, 0U) == 0);
    motion_reset_dt_stats();
    test_step_ms(25U);
    test_step_ms(25U);
    motion_get_dt_stats(&stats);
    CHECK(stats.consecutive_overruns == 2U);
    CHECK(!stats.control_overrun);
    motion_get_calibration_summary(&summary);
    CHECK(summary.fault == MOTION_FAULT_NONE);
    CHECK(summary.calibrated);
    CHECK(!stats.control_overrun);

    test_step_ms(10U);
    motion_get_dt_stats(&stats);
    CHECK(stats.consecutive_overruns == 0U);
    CHECK(!stats.control_overrun);
    motion_get_calibration_summary(&summary);
    CHECK(summary.fault == MOTION_FAULT_NONE);
    CHECK(summary.calibrated);
    return 0;
}

static int test_three_overruns_fault_stop(void)
{
    motion_dt_stats_t stats;
    motion_calibration_summary_t summary;
    motion_wheel_state_t wheels[4];

    CHECK(setup_motion(1000U, 0U) == 0);
    motion_reset_dt_stats();
    motion_cmd_straight(100, 90000);
    test_step_ms(10U);
    CHECK(!all_motor_outputs_low()); /* command actually drives outputs */
    test_step_ms(25U);
    test_step_ms(25U);
    motion_get_calibration_summary(&summary);
    CHECK(summary.fault == MOTION_FAULT_NONE);
    CHECK(summary.calibrated);
    test_step_ms(25U);

    motion_get_dt_stats(&stats);
    CHECK(stats.control_overrun);
    CHECK(stats.consecutive_overruns == 3U);
    CHECK(stats.overrun_events == 1U);
    CHECK(stats.max_control_interval_us == 25000U);
    motion_get_calibration_summary(&summary);
    CHECK(summary.fault == MOTION_FAULT_CONTROL_OVERRUN);
    CHECK(!summary.calibrated);
    CHECK(all_motor_outputs_low());
    motion_get_wheel_state(wheels);
    for (uint32_t i = 0U; i < 4U; i++) {
        CHECK(wheels[i].pwm_out == 0);
        CHECK(wheels[i].target_mm_s == 0);
    }
    return 0;
}

int main(void)
{
    if (test_variable_dt_and_max() != 0 ||
        test_non_1000hz_and_wrap() != 0 ||
        test_two_overruns_reset_by_normal() != 0 ||
        test_three_overruns_fault_stop() != 0) {
        return 1;
    }
    printf("test_motion_dt PASS\n");
    return 0;
}
