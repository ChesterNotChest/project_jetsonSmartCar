#include "pm25.h"

#include "at32f403a_407_board.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "sensor_adc.h"

/*
 * Course task 12: PM2.5 sensor (GP2Y1010AU0F).
 *
 *   PA6 / ADC2 channel 6 = VO (analog output)
 *   PC8                  = LED drive, active low
 *
 * The pulse sequence and the 0.17 * ADC - 0.1 conversion are the values given
 * by the course document.  They are not a field calibration; see the delivery
 * report for the hardware caveat.
 */
#define PM25_ADC_CHANNEL ADC_CHANNEL_6
#define PM25_ADC_PIN GPIO_PINS_6
#define PM25_LED_PIN GPIO_PINS_8
#define PM25_LED_GPIO GPIOC

void pm25_init(void)
{
    gpio_init_type gpio_init_struct;

    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, TRUE);

    gpio_default_para_init(&gpio_init_struct);
    gpio_init_struct.gpio_mode = GPIO_MODE_ANALOG;
    gpio_init_struct.gpio_pins = PM25_ADC_PIN;
    gpio_init(GPIOA, &gpio_init_struct);

    gpio_default_para_init(&gpio_init_struct);
    gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio_init_struct.gpio_mode = GPIO_MODE_OUTPUT;
    gpio_init_struct.gpio_pins = PM25_LED_PIN;
    gpio_init_struct.gpio_pull = GPIO_PULL_UP;
    gpio_init(PM25_LED_GPIO, &gpio_init_struct);

    /* LED off before the first measurement pulse. */
    gpio_bits_set(PM25_LED_GPIO, PM25_LED_PIN);

    sensor_adc_init();
}

float pm25_get_data(void)
{
    uint16_t adc_value;

    /* Course timing: LED on for 280 us, sample, 23 us later LED off,
     * then a 9.68 ms recovery period (about 10 ms per sample). */
    gpio_bits_reset(PM25_LED_GPIO, PM25_LED_PIN);
    dwt_delay_us(280);

    adc_value = sensor_adc_read(PM25_ADC_CHANNEL);

    dwt_delay_us(23);
    gpio_bits_set(PM25_LED_GPIO, PM25_LED_PIN);
    dwt_delay_us(9680);

    if (adc_value == SENSOR_ADC_INVALID)
    {
        return PM25_INVALID;
    }

    /* Course formula, output in ug/m3. */
    return 0.17f * (float)adc_value - 0.1f;
}
