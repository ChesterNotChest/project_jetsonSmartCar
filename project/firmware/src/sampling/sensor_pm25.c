#include "sensor_pm25.h"

#include <stddef.h>

#include "cmsis_os2.h"
#include "los_interrupt.h"
#include "platform/route_car_resources.h"
#include "sensor_adc.h"
#include "at32f403a_407.h"
#include "at32f403a_407_adc.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"

#define PM25_LED_PORT GPIOC
#define PM25_LED_PIN GPIO_PINS_8
#define PM25_PULSE_LOW_US 280U
#define PM25_HOLD_US 23U
#define PM25_RECOVERY_US 9680U

static volatile bool s_initialized;

static void pm25_led_write(bool high)
{
    uint32_t state = LOS_IntLock();

    if (high) {
        gpio_bits_set(PM25_LED_PORT, PM25_LED_PIN);
    } else {
        gpio_bits_reset(PM25_LED_PORT, PM25_LED_PIN);
    }
    LOS_IntRestore(state);
}

void sensor_pm25_force_high(void)
{
    pm25_led_write(true);
}

void sensor_pm25_init(void)
{
    gpio_init_type gpio;

    if (s_initialized) {
        /* Keep the LED off if init is re-entered before ADC calibration. */
        pm25_led_write(true);
        return;
    }

    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, AT_TRUE);

    /* Set the output latch high before switching PC8 to output mode. */
    gpio_bits_set(PM25_LED_PORT, PM25_LED_PIN);
    gpio_default_para_init(&gpio);
    gpio.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio.gpio_mode = GPIO_MODE_OUTPUT;
    gpio.gpio_pull = GPIO_PULL_UP;
    gpio.gpio_pins = PM25_LED_PIN;
    gpio_init(PM25_LED_PORT, &gpio);
    gpio_bits_set(PM25_LED_PORT, PM25_LED_PIN);

    s_initialized = true;
}

bool sensor_pm25_ready(void)
{
    return s_initialized;
}

void sensor_pm25_read(sensor_pm25_sample_t *out, uint32_t budget_ms)
{
    uint16_t raw = SENSOR_ADC_INVALID;
    int32_t course_milli;

    if (out == NULL) {
        return;
    }

    out->adc = -1;
    out->course_milli = -1;
    out->quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;

    if (!s_initialized || budget_ms == 0U) {
        sensor_pm25_force_high();
        return;
    }

    /*
     * Acquire the shared ADC mutex and select ADC2_IN6 BEFORE driving PC8
     * low.  Lock contention therefore cannot stretch the 280 us low pulse;
     * PC8 stays high if the lock cannot be acquired within the budget.
     */
    sensor_pm25_force_high();
    if (!sensor_adc_lock_channel(ADC_CHANNEL_6, budget_ms)) {
        sensor_pm25_force_high();
        return;
    }

    /* LED on (active low), 280 us pre-pulse before ADC trigger. */
    pm25_led_write(false);
    if (!sensor_adc_delay_us(PM25_PULSE_LOW_US)) {
        sensor_pm25_force_high();
        sensor_adc_unlock();
        return;
    }

    raw = sensor_adc_convert_locked();
    if (raw == SENSOR_ADC_INVALID) {
        /* Conversion timeout/failure: restore PC8 high promptly and unlock. */
        sensor_pm25_force_high();
        sensor_adc_unlock();
        return;
    }

    /* Keep LED low for 23 us after conversion, then always restore high. */
    if (!sensor_adc_delay_us(PM25_HOLD_US)) {
        sensor_pm25_force_high();
        sensor_adc_unlock();
        return;
    }
    sensor_pm25_force_high();
    sensor_adc_unlock();

    if (raw > SENSOR_ADC_MAX_VALUE) {
        out->adc = -1;
        out->course_milli = -1;
        out->quality = (uint8_t)SAMPLING_QUALITY_INVALID;
        return;
    }

    /* Recovery period before the next ~10 ms cycle; PC8 is already high. */
    if (!sensor_adc_delay_us(PM25_RECOVERY_US)) {
        out->adc = -1;
        out->course_milli = -1;
        out->quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;
        return;
    }

    course_milli = (int32_t)170 * (int32_t)raw - 100;
    out->adc = (int16_t)raw;
    out->course_milli = course_milli;
    if (raw == 0U || course_milli < 0) {
        out->quality = (uint8_t)SAMPLING_QUALITY_INVALID;
    } else {
        out->quality = (uint8_t)SAMPLING_QUALITY_OK;
    }
}
