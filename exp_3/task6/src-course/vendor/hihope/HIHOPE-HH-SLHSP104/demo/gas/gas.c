#include "gas.h"

#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "sensor_adc.h"

/*
 * Course task 10: combustible-gas sensor on PA4 / ADC2 channel 4.
 *
 * Note on the course document: its gas_init() configures PA4 as the analog
 * input, but gas_get_data() reads ADC_CHANNEL_5 (a copy/paste from the light
 * example).  On AT32F403A, PA4 is ADC2_IN4.  This implementation keeps the
 * pin chosen by gas_init() and therefore reads channel 4; it does not invent a
 * second pin or a calibration constant.  See docs/10.*.txt for the source.
 */
#define GAS_ADC_CHANNEL ADC_CHANNEL_4
#define GAS_ADC_PIN GPIO_PINS_4

void gas_init(void)
{
    gpio_init_type gpio_init_struct;

    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);

    gpio_default_para_init(&gpio_init_struct);
    gpio_init_struct.gpio_mode = GPIO_MODE_ANALOG;
    gpio_init_struct.gpio_pins = GAS_ADC_PIN;
    gpio_init(GPIOA, &gpio_init_struct);

    sensor_adc_init();
}

uint16_t gas_get_data(void)
{
    uint16_t adc_value = sensor_adc_read(GAS_ADC_CHANNEL);

    if (adc_value == SENSOR_ADC_INVALID)
    {
        return GAS_INVALID;
    }

    /* Course formula: the 12-bit ADC ratio is reported as a percentage. */
    return (uint16_t)(((float)adc_value / 4095.0f) * 100.0f);
}
