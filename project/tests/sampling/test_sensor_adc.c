#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sampling.h"
#include "sampling_stubs.h"
#include "sensor_adc.h"
#include "sensor_pm25.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            exit(1);                                                          \
        }                                                                     \
    } while (0)

static void test_timer_reads_bounded(void)
{
    uint32_t t0;
    uint32_t t1;
    uint32_t lock_sections0;

    stub_adc_set_calibration_init_stuck(true);
    t0 = stub_tmr3_read_count();
    lock_sections0 = stub_lock_sections();
    sensor_adc_init();
    t1 = stub_tmr3_read_count();

    CHECK(!sensor_adc_ready());
    CHECK((t1 - t0) >= 19999U && (t1 - t0) <= 20010U);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    CHECK(stub_lock_max_depth() <= 1U);
    /* 20 ms polling must not run inside an interrupt-disabled critical section. */
    CHECK(stub_lock_sections() - lock_sections0 < 16U);
    stub_adc_set_calibration_init_stuck(false);
}

int main(void)
{
    sensor_adc_stats_t stats;
    sensor_adc_stats_t before;
    uint16_t raw;
    uint32_t sel0;
    uint32_t trig0;
    uint32_t t0;
    uint32_t rel0;
    uint32_t lock_sections0;
    uint32_t timer_reads0;
    uint32_t polls0;

    stub_reset();
    sensor_adc_init();

    CHECK(sensor_adc_ready());
    CHECK(stub_clock_enabled(CRM_ADC2_PERIPH_CLOCK));
    CHECK(stub_clock_enabled(CRM_GPIOA_PERIPH_CLOCK));
    CHECK(stub_clock_enabled(CRM_GPIOC_PERIPH_CLOCK));
    CHECK(stub_adc_div_set_calls() == 1U);
    CHECK(stub_adc_div_get() == (uint32_t)CRM_ADC_DIV_6);
    CHECK(stub_adc_base_config_calls() == 1U);
    CHECK(stub_adc_base_align() == (uint32_t)ADC_RIGHT_ALIGNMENT);
    CHECK(stub_adc_base_length() == 1U);
    CHECK(stub_adc_combine_mode() == (uint32_t)ADC_INDEPENDENT_MODE);
    CHECK(stub_adc_enabled());
    CHECK(stub_adc_trigger_select_calls() == 1U);
    CHECK(stub_adc_trigger_select_enabled());
    CHECK(stub_adc_trigger_select_source() ==
          (uint32_t)ADC12_ORDINARY_TRIG_SOFTWARE);
    CHECK(stub_adc_calibration_init_calls() == 1U);
    CHECK(stub_adc_calibration_start_calls() == 1U);

    CHECK(stub_gpio_configured(GPIOA, GPIO_PINS_4));
    CHECK(stub_gpio_mode(GPIOA, GPIO_PINS_4) == GPIO_MODE_ANALOG);
    CHECK(stub_gpio_configured(GPIOA, GPIO_PINS_6));
    CHECK(stub_gpio_mode(GPIOA, GPIO_PINS_6) == GPIO_MODE_ANALOG);
    CHECK(stub_gpio_configured(GPIOC, GPIO_PINS_8));
    CHECK(stub_gpio_mode(GPIOC, GPIO_PINS_8) == GPIO_MODE_OUTPUT);
    CHECK(stub_gpio_out_type(GPIOC, GPIO_PINS_8) ==
          GPIO_OUTPUT_PUSH_PULL);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));

    CHECK(stub_tmr3_configured());
    CHECK(stub_tmr3_enabled());
    CHECK(stub_tmr3_period() == 0xFFFFU);
    /*
     * AT32F403A manual section 4: timer clock is PCLK when APB prescaler is
     * 1, otherwise 2 x PCLK.  route_car system_clock_config has AHB=240 MHz
     * and APB1 divider=2 (PCLK1=120 MHz), so TMR3 input is 240 MHz and
     * divisor is 240 MHz / 1 MHz - 1 = 239.
     */
    CHECK(stub_tmr3_div() == 239U);
    CHECK(stub_tmr3_count_dir() == (uint32_t)TMR_COUNT_UP);
    CHECK(stub_tmr3_clock_div() == (uint32_t)TMR_CLOCK_DIV1);
    CHECK(stub_tmr3_reset_calls() == 1U);
    CHECK(stub_clocks_freq_calls() >= 1U);

    /* APB1 prescaler 1: timer clock = PCLK1 = 120 MHz -> div 119. */
    stub_crm_set_clocks(120000000U, 120000000U, 120000000U, 120000000U);
    sensor_adc_init();
    CHECK(sensor_adc_ready());
    CHECK(stub_tmr3_div() == 119U);

    /* APB1 prescaler 2: 2 * PCLK1 = 2 * 120 = 240 MHz -> div 239. */
    stub_crm_set_clocks(240000000U, 240000000U, 120000000U, 120000000U);
    sensor_adc_init();
    CHECK(sensor_adc_ready());
    CHECK(stub_tmr3_div() == 239U);

    /* APB1 prescaler 4: 2 * PCLK1 = 2 * 60 = 120 MHz -> div 119. */
    stub_crm_set_clocks(240000000U, 240000000U, 120000000U, 60000000U);
    sensor_adc_init();
    CHECK(sensor_adc_ready());
    CHECK(stub_tmr3_div() == 119U);

    /* Restore the real route_car clock combination for timing tests. */
    stub_crm_set_clocks(240000000U, 240000000U, 120000000U, 120000000U);
    sensor_adc_init();
    CHECK(sensor_adc_ready());
    CHECK(stub_tmr3_div() == 239U);

    /* Channel switch and serialization under the shared ADC mutex. */
    stub_adc_set_raw(4U, 2048U);
    stub_adc_set_raw(6U, 300U);
    sel0 = stub_adc_channel_select_count();
    trig0 = stub_adc_trigger_count();
    raw = sensor_adc_read(ADC_CHANNEL_4);
    CHECK(raw == 2048U);
    raw = sensor_adc_read(ADC_CHANNEL_6);
    CHECK(raw == 300U);
    CHECK(stub_adc_channel_select_count() == sel0 + 2U);
    CHECK(stub_adc_channel_select_seq(sel0) == 4U);
    CHECK(stub_adc_channel_select_seq(sel0 + 1U) == 6U);
    CHECK(stub_adc_trigger_count() == trig0 + 2U);
    CHECK(stub_adc_trigger_seq_channel(trig0) == 4U);
    CHECK(stub_adc_trigger_seq_channel(trig0 + 1U) == 6U);
    CHECK(stub_adc_last_sampletime() == (uint32_t)ADC_SAMPLETIME_28_5);
    CHECK(stub_adc_last_channel() == 6);
    CHECK(stub_adc_last_data_channel() == 6);
    CHECK(stub_adc_data_read_count() == 2U);
    CHECK(stub_adc_mutex_violations() == 0U);
    CHECK(!stub_adc_mutex_is_locked());
    CHECK(stub_mutex_acquires() == 2U);
    CHECK(stub_mutex_releases() == 2U);
    CHECK(stub_adc_max_lock_depth() == 0U);
    CHECK(stub_tmr3_max_lock_depth() == 0U);
    CHECK(stub_lock_max_depth() <= 1U);

    /* Lock acquisition timeout: bounded wait, sentinel, next read succeeds. */
    sensor_adc_get_stats(&before);
    stub_mutex_force_fail(true);
    t0 = stub_tick();
    rel0 = stub_mutex_releases();
    sel0 = stub_adc_channel_select_count();
    raw = sensor_adc_read_budget(ADC_CHANNEL_4, 200U);
    CHECK(raw == SENSOR_ADC_INVALID);
    CHECK(stub_tick() - t0 == 50U);
    CHECK(stub_mutex_releases() == rel0);
    CHECK(stub_adc_channel_select_count() == sel0);
    CHECK(!stub_adc_mutex_is_locked());
    sensor_adc_get_stats(&stats);
    CHECK(stats.lock_timeouts == before.lock_timeouts + 1U);
    CHECK(stats.mutex_acquires == before.mutex_acquires);
    CHECK(stats.mutex_releases == before.mutex_releases);

    /* Budget smaller than the 50 ms lock limit is respected too. */
    t0 = stub_tick();
    raw = sensor_adc_read_budget(ADC_CHANNEL_4, 5U);
    CHECK(raw == SENSOR_ADC_INVALID);
    CHECK(stub_tick() - t0 == 5U);
    stub_mutex_force_fail(false);

    raw = sensor_adc_read_budget(ADC_CHANNEL_4, 200U);
    CHECK(raw == 2048U);
    CHECK(stub_mutex_acquires() == stub_mutex_releases());
    CHECK(!stub_adc_mutex_is_locked());

    /* Conversion timeout releases the mutex and the next read succeeds. */
    sensor_adc_get_stats(&before);
    stub_adc_set_never_complete(6U, true);
    t0 = stub_tick();
    rel0 = stub_mutex_releases();
    lock_sections0 = stub_lock_sections();
    raw = sensor_adc_read_budget(ADC_CHANNEL_6, 100U);
    CHECK(raw == SENSOR_ADC_INVALID);
    CHECK(stub_tick() - t0 >= 10U && stub_tick() - t0 <= 12U);
    CHECK(stub_mutex_releases() == rel0 + 1U);
    CHECK(!stub_adc_mutex_is_locked());
    CHECK(stub_adc_max_lock_depth() == 0U);
    CHECK(stub_tmr3_max_lock_depth() == 0U);
    CHECK(stub_lock_sections() - lock_sections0 < 16U);
    sensor_adc_get_stats(&stats);
    CHECK(stats.conversion_timeouts == before.conversion_timeouts + 1U);
    CHECK(stats.mutex_acquires == stats.mutex_releases);
    stub_adc_set_never_complete(6U, false);
    stub_adc_set_raw(6U, 1234U);
    raw = sensor_adc_read_budget(ADC_CHANNEL_6, 100U);
    CHECK(raw == 1234U);
    CHECK(!stub_adc_mutex_is_locked());

    /* Zero budget maps to the timeout sentinel without touching the ADC. */
    sel0 = stub_adc_channel_select_count();
    raw = sensor_adc_read_budget(ADC_CHANNEL_4, 0U);
    CHECK(raw == SENSOR_ADC_INVALID);
    CHECK(stub_adc_channel_select_count() == sel0);

    /* Calibration init timeout: bounded 20 ms, ADC unavailable, PC8 high. */
    sensor_adc_get_stats(&before);
    test_timer_reads_bounded();
    sensor_adc_get_stats(&stats);
    CHECK(stats.init_failures == before.init_failures + 1U);
    polls0 = stub_adc_calibration_init_polls();
    CHECK(polls0 > 0U);
    raw = sensor_adc_read(ADC_CHANNEL_4);
    CHECK(raw == SENSOR_ADC_INVALID);
    CHECK(!stub_adc_mutex_is_locked());
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));

    /* Calibration start timeout: also bounded and marked unavailable. */
    sensor_adc_get_stats(&before);
    stub_adc_set_calibration_start_stuck(true);
    t0 = stub_tmr3_read_count();
    polls0 = stub_adc_calibration_start_polls();
    sensor_adc_init();
    CHECK(!sensor_adc_ready());
    CHECK(stub_adc_calibration_start_polls() > polls0);
    CHECK((stub_tmr3_read_count() - t0) >= 19999U &&
          (stub_tmr3_read_count() - t0) <= 20010U);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    sensor_adc_get_stats(&stats);
    CHECK(stats.init_failures == before.init_failures + 1U);
    stub_adc_set_calibration_start_stuck(false);

    /* Re-init after clearing the calibration fault succeeds. */
    sensor_adc_init();
    CHECK(sensor_adc_ready());
    stub_adc_set_raw(4U, 777U);
    raw = sensor_adc_read(ADC_CHANNEL_4);
    CHECK(raw == 777U);
    CHECK(!stub_adc_mutex_is_locked());
    CHECK(stub_mutex_acquires() == stub_mutex_releases());
    CHECK(stub_adc_mutex_violations() == 0U);
    timer_reads0 = stub_tmr3_max_lock_depth();
    CHECK(timer_reads0 == 0U);

    /* Stalled TMR3: delay is bounded, reports failure, never hangs. */
    sensor_adc_get_stats(&before);
    stub_tmr3_set_stalled(true);
    CHECK(!sensor_adc_delay_us(280U));
    sensor_adc_get_stats(&stats);
    CHECK(stats.timer_faults == before.timer_faults + 1U);
    stub_tmr3_set_stalled(false);

    /* Stalled TMR3 during calibration: bounded 20 ms guard, ADC unavailable. */
    sensor_adc_get_stats(&before);
    stub_adc_set_calibration_init_stuck(true);
    stub_tmr3_set_stalled(true);
    t0 = stub_tmr3_read_count();
    sensor_adc_init();
    CHECK(!sensor_adc_ready());
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    CHECK((stub_tmr3_read_count() - t0) >= 16U);
    CHECK((stub_tmr3_read_count() - t0) < 1500000U);
    sensor_adc_get_stats(&stats);
    CHECK(stats.init_failures == before.init_failures + 1U);
    CHECK(stats.timer_faults == before.timer_faults + 1U);
    stub_adc_set_calibration_init_stuck(false);
    stub_tmr3_set_stalled(false);
    sensor_adc_init();
    CHECK(sensor_adc_ready());

    /* Stalled TMR3 during conversion: bounded timeout, lock released. */
    sensor_adc_get_stats(&before);
    stub_adc_set_raw(4U, 321U);
    stub_adc_set_never_complete(4U, true);
    stub_tmr3_set_stalled(true);
    t0 = stub_tmr3_read_count();
    rel0 = stub_mutex_releases();
    raw = sensor_adc_read_budget(ADC_CHANNEL_4, 1000U);
    CHECK(raw == SENSOR_ADC_INVALID);
    CHECK(!stub_adc_mutex_is_locked());
    CHECK(stub_mutex_releases() == rel0 + 1U);
    CHECK((stub_tmr3_read_count() - t0) >= 16U);
    CHECK((stub_tmr3_read_count() - t0) < 700000U);
    sensor_adc_get_stats(&stats);
    CHECK(stats.conversion_timeouts == before.conversion_timeouts + 1U);
    CHECK(stats.timer_faults == before.timer_faults + 1U);
    CHECK(stub_mutex_acquires() == stub_mutex_releases());
    stub_tmr3_set_stalled(false);
    stub_adc_set_never_complete(4U, false);
    raw = sensor_adc_read_budget(ADC_CHANNEL_4, 1000U);
    CHECK(raw == 321U);

#ifdef ROUTE_CAR_TEST_HOOKS
    /* Test-build injection hooks: forced timeout and raw override. */
    sensor_adc_get_stats(&before);
    route_car_test_sampling_set_adc_timeout(true);
    raw = sensor_adc_read(ADC_CHANNEL_4);
    CHECK(raw == SENSOR_ADC_INVALID);
    CHECK(!stub_adc_mutex_is_locked());
    sensor_adc_get_stats(&stats);
    CHECK(stats.conversion_timeouts == before.conversion_timeouts + 1U);
    route_car_test_sampling_set_adc_timeout(false);

    stub_adc_set_raw(6U, 55U);
    route_car_test_sampling_set_adc_raw(6U, 4096U, true);
    raw = sensor_adc_read(ADC_CHANNEL_6);
    CHECK(raw == 4096U);
    route_car_test_sampling_set_adc_raw(6U, 0U, false);
    raw = sensor_adc_read(ADC_CHANNEL_6);
    CHECK(raw == 55U);
#endif

    printf("test_sensor_adc: PASS\n");
    return 0;
}
