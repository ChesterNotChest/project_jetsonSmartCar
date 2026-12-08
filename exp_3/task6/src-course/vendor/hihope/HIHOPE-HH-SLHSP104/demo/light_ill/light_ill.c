#include "light_ill.h"

#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "sensor_adc.h"

/*
 * Course task 08: light sensor on PA5 / ADC2 channel 5.
 * The LDR (GL5528) and 560K resistor form a divider on the LDR_ADC1 net.
 */
#define LIGHT_ADC_CHANNEL ADC_CHANNEL_5
#define LIGHT_ADC_PIN GPIO_PINS_5

void light_init(void)
{
    gpio_init_type gpio_init_struct;

    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);

    gpio_default_para_init(&gpio_init_struct);
    gpio_init_struct.gpio_mode = GPIO_MODE_ANALOG;
    gpio_init_struct.gpio_pins = LIGHT_ADC_PIN;
    gpio_init(GPIOA, &gpio_init_struct);

    sensor_adc_init();
}

uint16_t light_get_data(void)
{
    uint16_t adc_value = sensor_adc_read(LIGHT_ADC_CHANNEL);

    if (adc_value == SENSOR_ADC_INVALID)
    {
        return LIGHT_ILL_INVALID;
    }

    /* Course formula: the 12-bit ADC ratio is reported as a percentage. */
    return (uint16_t)(((float)adc_value / 4095.0f) * 100.0f);
}
