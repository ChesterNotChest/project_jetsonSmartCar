#include "sensor_mq2.h"

#include <stddef.h>

#include "sensor_adc.h"
#include "at32f403a_407_adc.h"

void sensor_mq2_read(sensor_mq2_sample_t *out, uint32_t budget_ms)
{
    uint16_t raw;

    if (out == NULL) {
        return;
    }

    out->adc = -1;
    out->permille = -1;
    out->quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;

    raw = sensor_adc_read_budget(ADC_CHANNEL_4, budget_ms);
    if (raw == SENSOR_ADC_INVALID) {
        return;
    }
    if (raw > SENSOR_ADC_MAX_VALUE) {
        out->quality = (uint8_t)SAMPLING_QUALITY_INVALID;
        return;
    }

    out->adc = (int16_t)raw;
    out->permille =
        (int16_t)(((uint32_t)raw * 1000U + 2047U) / 4095U);
    out->quality = (uint8_t)SAMPLING_QUALITY_OK;
}
