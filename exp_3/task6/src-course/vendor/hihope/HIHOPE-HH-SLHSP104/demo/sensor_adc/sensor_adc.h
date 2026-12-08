#ifndef SENSOR_ADC_H
#define SENSOR_ADC_H

#include <stdint.h>
#include "at32f403a_407_adc.h"

/*
 * Shared ADC2 helper for the three analog sensor demos in task 6.
 *
 * The course documents use ADC2 in independent, single-channel, software
 * triggered mode with 12-bit right-aligned results.  Keeping the setup in one
 * place makes the light, gas and PM2.5 images use exactly the same conversion
 * configuration.
 */

#define SENSOR_ADC_INVALID 0xFFFFU

void sensor_adc_init(void);
uint16_t sensor_adc_read(adc_channel_select_type channel);

#endif /* SENSOR_ADC_H */
