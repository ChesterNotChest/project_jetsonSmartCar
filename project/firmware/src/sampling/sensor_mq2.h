/*
 * MQ-2 combustible-gas sensor on PA4 / ADC2_IN4.
 * Course formula: gas_permille = (raw_adc * 1000 + 2047) / 4095.
 */
#ifndef ROUTE_CAR_SENSOR_MQ2_H
#define ROUTE_CAR_SENSOR_MQ2_H

#include <stdint.h>

#include "sampling.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t adc;       /* raw 0..4095, or -1 on failure */
    int16_t permille;  /* 0..1000 (ADC full-scale 0.1 %), or -1 */
    uint8_t quality;   /* sampling_quality_t */
} sensor_mq2_sample_t;

void sensor_mq2_read(sensor_mq2_sample_t *out, uint32_t budget_ms);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_SENSOR_MQ2_H */
