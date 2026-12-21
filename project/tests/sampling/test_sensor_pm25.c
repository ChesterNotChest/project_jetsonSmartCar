#include <stdio.h>
#include <stdlib.h>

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

static void find_pulse(uint32_t *low_index, uint32_t *high_index)
{
    uint32_t i;
    bool seen_low = false;

    *low_index = 0U;
    *high_index = 0U;
    for (i = 0U; i < stub_pc8_event_count(); i++) {
        const stub_pin_event_t *ev = stub_pc8_event_at(i);
        CHECK(ev != NULL);
        if (!seen_low && !ev->level) {
            *low_index = i;
            seen_low = true;
        } else if (seen_low && ev->level) {
            *high_index = i;
            return;
        }
    }
    CHECK(!"no PC8 low/high pulse recorded");
}

static void check_all_events_short_lock(void)
{
    uint32_t i;

    for (i = 0U; i < stub_pc8_event_count(); i++) {
        const stub_pin_event_t *ev = stub_pc8_event_at(i);
        CHECK(ev != NULL);
        CHECK(ev->lock_depth <= 1U);
    }
}

int main(void)
{
    sensor_pm25_sample_t sample;
    sensor_adc_stats_t stats_before;
    sensor_adc_stats_t stats_after;
    uint32_t low_i;
    uint32_t high_i;
    uint32_t low_t;
    uint32_t high_t;
    uint32_t trig_t;
    uint32_t end_t;
    uint32_t t0;
    uint32_t trigger0;
    uint32_t data_reads0;
    uint32_t rel0;
    uint32_t sel0;

    stub_reset();
    sensor_adc_init();
    CHECK(sensor_pm25_ready());
    CHECK(sensor_adc_ready());
    CHECK(stub_gpio_configured(GPIOC, GPIO_PINS_8));
    CHECK(stub_gpio_mode(GPIOC, GPIO_PINS_8) == GPIO_MODE_OUTPUT);
    CHECK(stub_gpio_out_type(GPIOC, GPIO_PINS_8) ==
          GPIO_OUTPUT_PUSH_PULL);
    CHECK(stub_gpio_pull(GPIOC, GPIO_PINS_8) == GPIO_PULL_UP);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    CHECK(stub_gpio_configured(GPIOA, GPIO_PINS_6));
    CHECK(stub_gpio_mode(GPIOA, GPIO_PINS_6) == GPIO_MODE_ANALOG);
    CHECK(stub_tmr3_configured() && stub_tmr3_enabled());
    /* route_car APB1 divider=2 -> TMR3 input 240 MHz -> div 239. */
    CHECK(stub_tmr3_div() == 239U);
    CHECK(stub_tmr3_period() == 0xFFFFU);

    /* Normal sample raw=100 -> 16.900 ug/m3 (16900 milli). */
    stub_pc8_clear_events();
    stub_lock_reset_counters();
    stub_adc_set_raw(6U, 100U);
    sel0 = stub_adc_channel_select_count();
    t0 = stub_virtual_us();
    sensor_pm25_read(&sample, SAMPLING_BUDGET_MS);
    end_t = stub_virtual_us();
    CHECK(sample.adc == 100);
    CHECK(sample.course_milli == 16900);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_OK);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    CHECK(stub_pc8_event_count() >= 2U);
    find_pulse(&low_i, &high_i);
    CHECK(high_i > low_i);
    low_t = stub_pc8_event_at(low_i)->time_us;
    high_t = stub_pc8_event_at(high_i)->time_us;
    trig_t = stub_adc_last_trigger_us();
    CHECK(stub_adc_trigger_seq_channel(stub_adc_trigger_count() - 1U) == 6U);
    CHECK(stub_adc_last_channel() == 6);
    CHECK(stub_adc_last_sampletime() == (uint32_t)ADC_SAMPLETIME_28_5);
    /* ADC lock acquired and channel 6 selected before PC8 goes low. */
    CHECK(stub_adc_channel_select_count() == sel0 + 1U);
    CHECK(stub_adc_channel_select_seq(sel0) == 6U);
    CHECK(stub_adc_channel_select_us(sel0) <= low_t);
    CHECK(stub_pc8_event_at(low_i)->adc_mutex_locked);
    CHECK(stub_pc8_event_at(high_i)->adc_mutex_locked);
    CHECK(!stub_adc_mutex_is_locked());
    CHECK(low_t >= t0);
    CHECK(trig_t >= low_t + 279U && trig_t <= low_t + 284U);
    CHECK(high_t >= trig_t + 22U && high_t <= trig_t + 26U);
    CHECK(high_t >= low_t + 302U && high_t <= low_t + 307U);
    CHECK(end_t >= high_t + 9677U && end_t <= high_t + 9685U);
    CHECK(end_t >= low_t + 9981U && end_t <= low_t + 9991U);
    CHECK(stub_pc8_event_at(stub_pc8_event_count() - 1U)->level);
    check_all_events_short_lock();
    CHECK(stub_tmr3_max_lock_depth() == 0U);
    CHECK(stub_adc_max_lock_depth() == 0U);
    CHECK(stub_adc_mutex_violations() == 0U);
    CHECK(!stub_adc_mutex_is_locked());
    CHECK(stub_mutex_acquires() == stub_mutex_releases());
    CHECK(stub_lock_max_depth() <= 1U);

    /*
     * ADC mutex contention: lock is attempted before PC8 goes low, so PC8
     * stays high for the whole (bounded) 50 ms lock wait.
     */
    stub_mutex_force_fail(true);
    stub_pc8_clear_events();
    t0 = stub_tick();
    rel0 = stub_mutex_releases();
    trigger0 = stub_adc_trigger_count();
    sel0 = stub_adc_channel_select_count();
    sensor_pm25_read(&sample, 200U);
    CHECK(sample.adc == -1);
    CHECK(sample.course_milli == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    CHECK(stub_tick() - t0 == 50U);
    CHECK(stub_adc_trigger_count() == trigger0);
    CHECK(stub_adc_channel_select_count() == sel0);
    CHECK(stub_mutex_releases() == rel0);
    CHECK(!stub_adc_mutex_is_locked());
    {
        uint32_t i;
        for (i = 0U; i < stub_pc8_event_count(); i++) {
            CHECK(stub_pc8_event_at(i)->level);
        }
    }
    check_all_events_short_lock();
    stub_mutex_force_fail(false);
    stub_adc_set_raw(6U, 100U);
    sensor_pm25_read(&sample, SAMPLING_BUDGET_MS);
    CHECK(sample.adc == 100);
    CHECK(sample.course_milli == 16900);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_OK);

    /* Raw 0 -> -0.100 ug/m3 (-100 milli), negative value retained, INVALID. */
    stub_pc8_clear_events();
    stub_adc_set_raw(6U, 0U);
    sensor_pm25_read(&sample, SAMPLING_BUDGET_MS);
    CHECK(sample.adc == 0);
    CHECK(sample.course_milli == -100);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_INVALID);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    check_all_events_short_lock();

    /* Raw 4095 -> 696050 milli and OK. */
    stub_pc8_clear_events();
    stub_adc_set_raw(6U, 4095U);
    sensor_pm25_read(&sample, SAMPLING_BUDGET_MS);
    CHECK(sample.adc == 4095);
    CHECK(sample.course_milli == 696050);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_OK);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));

    /* Raw > 4095 -> -1 fields and INVALID. */
    stub_adc_set_raw(6U, 4096U);
    sensor_pm25_read(&sample, SAMPLING_BUDGET_MS);
    CHECK(sample.adc == -1);
    CHECK(sample.course_milli == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_INVALID);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));

    /* Internal ADC sentinel -> -1 fields and TIMEOUT. */
    stub_adc_set_raw(6U, SENSOR_ADC_INVALID);
    sensor_pm25_read(&sample, SAMPLING_BUDGET_MS);
    CHECK(sample.adc == -1);
    CHECK(sample.course_milli == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));

    /* Conversion timeout -> TIMEOUT, mutex released, PC8 restored high. */
    sensor_adc_get_stats(&stats_before);
    stub_adc_set_never_complete(6U, true);
    stub_pc8_clear_events();
    t0 = stub_virtual_us();
    sensor_pm25_read(&sample, SAMPLING_BUDGET_MS);
    end_t = stub_virtual_us();
    CHECK(sample.adc == -1);
    CHECK(sample.course_milli == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    CHECK(!stub_adc_mutex_is_locked());
    CHECK(stub_mutex_acquires() == stub_mutex_releases());
    CHECK(end_t - t0 >= 10250U && end_t - t0 <= 10450U);
    sensor_adc_get_stats(&stats_after);
    CHECK(stats_after.conversion_timeouts ==
          stats_before.conversion_timeouts + 1U);
    check_all_events_short_lock();
    stub_adc_set_never_complete(6U, false);

    /* Zero budget keeps PC8 high and returns TIMEOUT without ADC work. */
    trigger0 = stub_adc_trigger_count();
    sensor_pm25_read(&sample, 0U);
    CHECK(sample.adc == -1);
    CHECK(sample.course_milli == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    CHECK(stub_adc_trigger_count() == trigger0);

    /*
     * Stalled TMR3: pulse delay aborts via CPU-clock loop bound, PC8 restored
     * high, TIMEOUT fields, mutex released and no hang.
     */
    sensor_adc_get_stats(&stats_before);
    stub_tmr3_set_stalled(true);
    stub_pc8_clear_events();
    sensor_pm25_read(&sample, SAMPLING_BUDGET_MS);
    CHECK(sample.adc == -1);
    CHECK(sample.course_milli == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    CHECK(!stub_adc_mutex_is_locked());
    CHECK(stub_mutex_acquires() == stub_mutex_releases());
    CHECK(stub_pc8_event_count() >= 2U);
    find_pulse(&low_i, &high_i);
    CHECK(high_i > low_i);
    CHECK(stub_pc8_event_at(low_i)->adc_mutex_locked);
    CHECK(stub_pc8_event_at(high_i)->adc_mutex_locked);
    CHECK(stub_pc8_event_at(stub_pc8_event_count() - 1U)->level);
    check_all_events_short_lock();
    sensor_adc_get_stats(&stats_after);
    CHECK(stats_after.timer_faults > stats_before.timer_faults);
    stub_tmr3_set_stalled(false);
    stub_adc_set_raw(6U, 100U);
    sensor_pm25_read(&sample, SAMPLING_BUDGET_MS);
    CHECK(sample.adc == 100);
    CHECK(sample.course_milli == 16900);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_OK);

    /* Forced high restores PC8 after any abnormal low state. */
    gpio_bits_reset(GPIOC, GPIO_PINS_8);
    CHECK(!stub_gpio_level(GPIOC, GPIO_PINS_8));
    stub_pc8_clear_events();
    sensor_pm25_force_high();
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    CHECK(stub_pc8_event_count() == 1U);
    CHECK(stub_pc8_event_at(0U)->level);
    CHECK(stub_pc8_event_at(0U)->lock_depth == 1U);

    /* ADC calibration failure: PC8 stays high, no trigger, TIMEOUT fields. */
    stub_adc_set_calibration_init_stuck(true);
    sensor_adc_init();
    CHECK(!sensor_adc_ready());
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    trigger0 = stub_adc_trigger_count();
    data_reads0 = stub_adc_data_read_count();
    stub_pc8_clear_events();
    sensor_pm25_read(&sample, SAMPLING_BUDGET_MS);
    CHECK(sample.adc == -1);
    CHECK(sample.course_milli == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    CHECK(stub_adc_trigger_count() == trigger0);
    CHECK(stub_adc_data_read_count() == data_reads0);
    check_all_events_short_lock();
    stub_adc_set_calibration_init_stuck(false);
    sensor_adc_init();
    CHECK(sensor_adc_ready());

    printf("test_sensor_pm25: PASS\n");
    return 0;
}
