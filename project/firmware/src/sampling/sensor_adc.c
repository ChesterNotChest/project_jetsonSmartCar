#include "sensor_adc.h"

#include <stddef.h>

#include "cmsis_os2.h"
#include "platform/route_car_resources.h"
#include "sensor_pm25.h"
#include "at32f403a_407.h"
#include "at32f403a_407_adc.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_tmr.h"

#define SENSOR_ADC_TMR3_TARGET_HZ 1000000U
#define SENSOR_ADC_TMR3_DEFAULT_HZ 240000000U
#define SENSOR_ADC_CPU_DEFAULT_HZ 240000000U
#define SENSOR_ADC_CAL_TIMEOUT_US \
    (SAMPLING_ADC_CALIBRATION_TIMEOUT_MS * 1000U)

/*
 * Conservative CPU-clock iteration bound for timer-polling loops.  At least
 * this many CPU cycles can pass in timeout_us; assuming no loop body can run
 * in fewer than SENSOR_ADC_MIN_CYCLES_PER_ITERATION cycles gives an upper
 * bound that never false-triggers while TMR3 advances, but guarantees a
 * stalled counter cannot hang startup or the sampling thread.
 */
#define SENSOR_ADC_MIN_CYCLES_PER_ITERATION 4U

static volatile bool s_ready;
static volatile bool s_timer_ready;
static volatile bool s_locked;
static adc_channel_select_type s_locked_channel;
static uint32_t s_session_budget_ms;
static uint32_t s_session_start_tick;
static uint32_t s_session_hz;
static uint32_t s_cpu_hz;
static sensor_adc_stats_t s_stats;

#ifdef ROUTE_CAR_TEST_HOOKS
static volatile bool s_force_timeout;
static volatile bool s_raw_override_enable;
static volatile uint8_t s_raw_override_channel;
static volatile uint16_t s_raw_override_value;
#endif

static uint32_t ticks_to_ms(uint32_t start_tick, uint32_t hz)
{
    uint32_t now = osKernelGetTickCount();
    uint32_t delta = now - start_tick;

    if (hz == 0U || hz == 1000U) {
        return delta;
    }
    return (uint32_t)(((uint64_t)delta * 1000ULL) / (uint64_t)hz);
}

static uint32_t timing_loop_limit(uint32_t timeout_us)
{
    uint32_t cpu_hz = s_cpu_hz;
    uint64_t per_us;
    uint64_t limit;

    if (cpu_hz < SENSOR_ADC_TMR3_TARGET_HZ) {
        cpu_hz = SENSOR_ADC_CPU_DEFAULT_HZ;
    }
    per_us = ((uint64_t)cpu_hz +
              ((uint64_t)SENSOR_ADC_TMR3_TARGET_HZ *
               (uint64_t)SENSOR_ADC_MIN_CYCLES_PER_ITERATION) - 1ULL) /
             ((uint64_t)SENSOR_ADC_TMR3_TARGET_HZ *
              (uint64_t)SENSOR_ADC_MIN_CYCLES_PER_ITERATION);
    if (per_us == 0ULL) {
        per_us = 1ULL;
    }
    limit = per_us * (uint64_t)timeout_us;
    if (limit > 0x7FFFFFFFULL) {
        limit = 0x7FFFFFFFULL;
    }
    if (limit < 16ULL) {
        limit = 16ULL;
    }
    return (uint32_t)limit;
}

void sensor_adc_timer_ensure_init(void)
{
    crm_clocks_freq_type clocks;
    uint32_t cpu_hz;
    uint32_t timer_hz;
    uint32_t div;

    crm_periph_clock_enable(CRM_TMR3_PERIPH_CLOCK, AT_TRUE);
    clocks.sclk_freq = 0U;
    clocks.ahb_freq = 0U;
    clocks.apb2_freq = 0U;
    clocks.apb1_freq = 0U;
    clocks.adc_freq = 0U;
    crm_clocks_freq_get(&clocks);

    cpu_hz = clocks.ahb_freq;
    if (cpu_hz < SENSOR_ADC_TMR3_TARGET_HZ) {
        cpu_hz = clocks.sclk_freq;
    }
    if (cpu_hz < SENSOR_ADC_TMR3_TARGET_HZ) {
        cpu_hz = SENSOR_ADC_CPU_DEFAULT_HZ;
    }
    s_cpu_hz = cpu_hz;

    /*
     * AT32F403A reference manual section 4 (clock tree): timers use APB1/APB2
     * as their clock source; when the APB prescaler is 1 the timer clock is
     * APB clock, otherwise it is 2 x APB clock.  route_car system_clock_config
     * uses AHB=240 MHz and APB1 divider=2 (PCLK1=120 MHz), so TMR3 input is
     * 240 MHz.  Compare AHB vs APB1 to detect prescaler == 1 vs > 1.
     */
    if (clocks.apb1_freq < SENSOR_ADC_TMR3_TARGET_HZ) {
        timer_hz = SENSOR_ADC_TMR3_DEFAULT_HZ;
    } else if (clocks.ahb_freq != 0U &&
               clocks.apb1_freq != clocks.ahb_freq) {
        if (clocks.apb1_freq > (UINT32_MAX / 2U)) {
            timer_hz = SENSOR_ADC_TMR3_DEFAULT_HZ;
        } else {
            timer_hz = clocks.apb1_freq * 2U;
        }
    } else {
        timer_hz = clocks.apb1_freq;
    }
    if (timer_hz < SENSOR_ADC_TMR3_TARGET_HZ) {
        timer_hz = SENSOR_ADC_TMR3_DEFAULT_HZ;
    }

    div = timer_hz / SENSOR_ADC_TMR3_TARGET_HZ;
    if (div == 0U) {
        div = 1U;
    }
    div -= 1U;

    tmr_reset(TMR3);
    tmr_base_init(TMR3, 0xFFFFU, div);
    tmr_cnt_dir_set(TMR3, TMR_COUNT_UP);
    tmr_clock_source_div_set(TMR3, TMR_CLOCK_DIV1);
    tmr_counter_value_set(TMR3, 0U);
    tmr_counter_enable(TMR3, AT_TRUE);
    s_timer_ready = true;
}

uint16_t sensor_adc_timer_now_us(void)
{
    return (uint16_t)tmr_counter_value_get(TMR3);
}

bool sensor_adc_delay_us(uint32_t delay_us)
{
    uint32_t remaining = delay_us;

    if (!s_timer_ready) {
        sensor_adc_timer_ensure_init();
    }
    while (remaining > 0U) {
        uint32_t slice = remaining;
        uint16_t start;
        uint16_t now;
        uint32_t iterations = 0U;
        uint32_t limit;

        if (slice > 30000U) {
            slice = 30000U;
        }
        limit = timing_loop_limit(slice);
        start = sensor_adc_timer_now_us();
        do {
            now = sensor_adc_timer_now_us();
            if ((uint16_t)(now - start) >= (uint16_t)slice) {
                break;
            }
            if (++iterations >= limit) {
                s_stats.timer_faults++;
                return false;
            }
        } while (true);
        remaining -= slice;
    }
    return true;
}

static bool calibration_wait_timeout(bool init_phase)
{
    uint16_t start = sensor_adc_timer_now_us();
    uint32_t iterations = 0U;
    uint32_t limit = timing_loop_limit(SENSOR_ADC_CAL_TIMEOUT_US);

    if (init_phase) {
        while (adc_calibration_init_status_get(ADC2) != RESET) {
            if ((uint16_t)(sensor_adc_timer_now_us() - start) >=
                (uint16_t)SENSOR_ADC_CAL_TIMEOUT_US) {
                return true;
            }
            if (++iterations >= limit) {
                s_stats.timer_faults++;
                return true;
            }
        }
    } else {
        while (adc_calibration_status_get(ADC2) != RESET) {
            if ((uint16_t)(sensor_adc_timer_now_us() - start) >=
                (uint16_t)SENSOR_ADC_CAL_TIMEOUT_US) {
                return true;
            }
            if (++iterations >= limit) {
                s_stats.timer_faults++;
                return true;
            }
        }
    }
    return false;
}

void sensor_adc_init(void)
{
    gpio_init_type gpio;
    adc_base_config_type base;

    s_ready = false;
    s_locked = false;
    s_stats.init_attempts++;

    /* PC8 must already be high before ADC calibration starts. */
    sensor_pm25_init();
    sensor_pm25_force_high();
    s_timer_ready = false;
    sensor_adc_timer_ensure_init();

    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, AT_TRUE);
    gpio_default_para_init(&gpio);
    gpio.gpio_mode = GPIO_MODE_ANALOG;
    gpio.gpio_pull = GPIO_PULL_NONE;
    gpio.gpio_pins = (uint16_t)(GPIO_PINS_4 | GPIO_PINS_6);
    gpio_init(GPIOA, &gpio);

    crm_periph_clock_enable(CRM_ADC2_PERIPH_CLOCK, AT_TRUE);
    crm_adc_clock_div_set(CRM_ADC_DIV_6);
    adc_combine_mode_select(ADC_INDEPENDENT_MODE);

    adc_base_default_para_init(&base);
    base.data_align = ADC_RIGHT_ALIGNMENT;
    base.ordinary_channel_length = 1U;
    base.repeat_mode = AT_FALSE;
    base.sequence_mode = AT_FALSE;
    adc_base_config(ADC2, &base);
    adc_ordinary_conversion_trigger_set(ADC2, ADC12_ORDINARY_TRIG_SOFTWARE,
                                        AT_TRUE);
    adc_enable(ADC2, AT_TRUE);

    adc_calibration_init(ADC2);
    if (calibration_wait_timeout(true)) {
        s_stats.init_failures++;
        sensor_pm25_force_high();
        return;
    }
    adc_calibration_start(ADC2);
    if (calibration_wait_timeout(false)) {
        s_stats.init_failures++;
        sensor_pm25_force_high();
        return;
    }

    s_ready = true;
    sensor_pm25_force_high();
}

bool sensor_adc_ready(void)
{
    return s_ready;
}

static bool channel_valid(adc_channel_select_type channel)
{
    return (channel == ADC_CHANNEL_4) || (channel == ADC_CHANNEL_6);
}

bool sensor_adc_lock_channel(adc_channel_select_type channel,
                             uint32_t budget_ms)
{
    osMutexId_t mutex;
    uint32_t hz;
    uint32_t lock_ms;
    uint32_t lock_elapsed_ms;
    uint32_t lock_start_tick;

    s_stats.reads++;
    if (!s_ready) {
        return false;
    }
    if (!channel_valid(channel)) {
        s_stats.invalid_channel++;
        return false;
    }
    if (budget_ms == 0U) {
        s_stats.conversion_timeouts++;
        return false;
    }
    if (s_locked) {
        s_stats.lock_timeouts++;
        return false;
    }

    mutex = route_car_adc_mutex();
    if (mutex == NULL) {
        s_stats.lock_timeouts++;
        return false;
    }

    lock_ms = budget_ms;
    if (lock_ms > SAMPLING_ADC_LOCK_TIMEOUT_MS) {
        lock_ms = SAMPLING_ADC_LOCK_TIMEOUT_MS;
    }
    if (lock_ms == 0U) {
        s_stats.lock_timeouts++;
        return false;
    }

    hz = osKernelGetTickFreq();
    lock_start_tick = osKernelGetTickCount();
    if (osMutexAcquire(mutex, route_car_ms_to_ticks(lock_ms)) != osOK) {
        s_stats.lock_timeouts++;
        return false;
    }
    s_stats.mutex_acquires++;

    lock_elapsed_ms = ticks_to_ms(lock_start_tick, hz);
    if (lock_elapsed_ms >= budget_ms) {
        s_stats.conversion_timeouts++;
        (void)osMutexRelease(mutex);
        s_stats.mutex_releases++;
        return false;
    }

    s_locked = true;
    s_locked_channel = channel;
    s_session_budget_ms = budget_ms;
    s_session_start_tick = lock_start_tick;
    s_session_hz = hz;
    adc_ordinary_channel_set(ADC2, channel, 1U, ADC_SAMPLETIME_28_5);
    return true;
}

uint16_t sensor_adc_convert_locked(void)
{
    uint32_t elapsed_ms;
    uint32_t remaining_ms;
    uint32_t conv_ms;
    uint32_t conv_us;
    uint32_t iterations = 0U;
    uint32_t limit;
    uint16_t raw = SENSOR_ADC_INVALID;
    uint16_t start_us = 0U;
    bool done = false;
    bool have_start = false;

    if (!s_locked) {
        s_stats.conversion_timeouts++;
        return SENSOR_ADC_INVALID;
    }

    elapsed_ms = ticks_to_ms(s_session_start_tick, s_session_hz);
    remaining_ms = (elapsed_ms >= s_session_budget_ms)
                       ? 0U
                       : (s_session_budget_ms - elapsed_ms);
    if (remaining_ms == 0U) {
        s_stats.conversion_timeouts++;
        return SENSOR_ADC_INVALID;
    }

    conv_ms = remaining_ms;
    if (conv_ms > SAMPLING_ADC_CONVERSION_TIMEOUT_MS) {
        conv_ms = SAMPLING_ADC_CONVERSION_TIMEOUT_MS;
    }
    conv_us = conv_ms * 1000U;
    limit = timing_loop_limit(conv_us);

#ifdef ROUTE_CAR_TEST_HOOKS
    if (s_force_timeout) {
        s_stats.conversion_timeouts++;
        return SENSOR_ADC_INVALID;
    }
#endif

    adc_flag_clear(ADC2, ADC_CCE_FLAG);
    adc_ordinary_software_trigger_enable(ADC2, AT_TRUE);

    for (;;) {
        if (adc_flag_get(ADC2, ADC_CCE_FLAG) != RESET) {
            done = true;
            break;
        }
        if (!have_start) {
            start_us = sensor_adc_timer_now_us();
            have_start = true;
        } else if ((uint16_t)(sensor_adc_timer_now_us() - start_us) >=
                   (uint16_t)conv_us) {
            break;
        }
        if (++iterations >= limit) {
            s_stats.timer_faults++;
            break;
        }
    }

    if (done) {
        adc_flag_clear(ADC2, ADC_CCE_FLAG);
        raw = adc_ordinary_conversion_data_get(ADC2);
        s_stats.ok_reads++;
#ifdef ROUTE_CAR_TEST_HOOKS
        if (s_raw_override_enable &&
            s_locked_channel ==
                (adc_channel_select_type)s_raw_override_channel) {
            raw = s_raw_override_value;
        }
#endif
    } else {
        s_stats.conversion_timeouts++;
        raw = SENSOR_ADC_INVALID;
    }

    (void)conv_us;
    return raw;
}

void sensor_adc_unlock(void)
{
    osMutexId_t mutex;

    if (!s_locked) {
        return;
    }
    mutex = route_car_adc_mutex();
    if (mutex != NULL) {
        (void)osMutexRelease(mutex);
        s_stats.mutex_releases++;
    }
    s_locked = false;
}

uint16_t sensor_adc_read_budget(adc_channel_select_type channel,
                                uint32_t budget_ms)
{
    uint16_t raw;

    if (!sensor_adc_lock_channel(channel, budget_ms)) {
        return SENSOR_ADC_INVALID;
    }
    raw = sensor_adc_convert_locked();
    sensor_adc_unlock();
    return raw;
}

uint16_t sensor_adc_read(adc_channel_select_type channel)
{
    return sensor_adc_read_budget(channel, SAMPLING_BUDGET_MS);
}

void sensor_adc_get_stats(sensor_adc_stats_t *stats)
{
    if (stats == NULL) {
        return;
    }
    stats->init_attempts = s_stats.init_attempts;
    stats->init_failures = s_stats.init_failures;
    stats->reads = s_stats.reads;
    stats->ok_reads = s_stats.ok_reads;
    stats->lock_timeouts = s_stats.lock_timeouts;
    stats->conversion_timeouts = s_stats.conversion_timeouts;
    stats->invalid_channel = s_stats.invalid_channel;
    stats->mutex_acquires = s_stats.mutex_acquires;
    stats->mutex_releases = s_stats.mutex_releases;
    stats->timer_faults = s_stats.timer_faults;
}

#ifdef ROUTE_CAR_TEST_HOOKS
void route_car_test_sampling_set_adc_timeout(bool enable)
{
    s_force_timeout = enable;
}

void route_car_test_sampling_set_adc_raw(uint8_t channel, uint16_t raw,
                                         bool enable)
{
    if (!enable) {
        s_raw_override_enable = false;
        return;
    }
    if (channel == SAMPLING_GAS_ADC_CHANNEL ||
        channel == SAMPLING_PM25_ADC_CHANNEL) {
        s_raw_override_channel = channel;
        s_raw_override_value = raw;
        s_raw_override_enable = true;
    }
}
#endif
