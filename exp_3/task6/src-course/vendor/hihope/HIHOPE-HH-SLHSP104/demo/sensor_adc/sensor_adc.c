#include "sensor_adc.h"

#include "at32f403a_407_crm.h"

/* Bounded polling keeps a missing/broken ADC from hanging the demo thread. */
#define SENSOR_ADC_TIMEOUT 1000000U

void sensor_adc_init(void)
{
    adc_base_config_type adc_base_struct;

    crm_periph_clock_enable(CRM_ADC2_PERIPH_CLOCK, TRUE);
    crm_adc_clock_div_set(CRM_ADC_DIV_6);

    adc_combine_mode_select(ADC_INDEPENDENT_MODE);
    adc_base_default_para_init(&adc_base_struct);
    adc_base_struct.data_align = ADC_RIGHT_ALIGNMENT;
    adc_base_struct.ordinary_channel_length = 1;
    adc_base_struct.repeat_mode = AT_FALSE;
    adc_base_struct.sequence_mode = AT_FALSE;
    adc_base_config(ADC2, &adc_base_struct);
    adc_ordinary_conversion_trigger_set(ADC2, ADC12_ORDINARY_TRIG_SOFTWARE, AT_TRUE);
    adc_enable(ADC2, AT_TRUE);

    adc_calibration_init(ADC2);
    while (adc_calibration_init_status_get(ADC2))
    {
        ;
    }
    adc_calibration_start(ADC2);
    while (adc_calibration_status_get(ADC2))
    {
        ;
    }
}

uint16_t sensor_adc_read(adc_channel_select_type channel)
{
    uint32_t timeout;

    adc_ordinary_channel_set(ADC2, channel, 1, ADC_SAMPLETIME_28_5);
    adc_ordinary_software_trigger_enable(ADC2, AT_TRUE);

    for (timeout = 0; timeout < SENSOR_ADC_TIMEOUT; timeout++)
    {
        if (adc_flag_get(ADC2, ADC_CCE_FLAG) != RESET)
        {
            adc_flag_clear(ADC2, ADC_CCE_FLAG);
            return adc_ordinary_conversion_data_get(ADC2);
        }
    }

    return SENSOR_ADC_INVALID;
}
