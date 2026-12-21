/*
 * PM2.5 GP2Y1010AU0F on PA6 / ADC2_IN6 with PC8 LED drive (active low).
 * Pulse timing: PC8 low 280 us, ADC trigger/read, keep low 23 us, PC8 high,
 * then 9680 us recovery (~10 ms period).  Formula:
 * pm_course_milli = 170 * raw_adc - 100 (unit 0.001 ug/m3).
 */
#ifndef ROUTE_CAR_SENSOR_PM25_H
#define ROUTE_CAR_SENSOR_PM25_H

#include <stdbool.h>
#include <stdint.h>

#include "sampling.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t adc;          /* raw 0..4095, or -1 on failure */
    int32_t course_milli; /* 170*raw-100, or -1 on failure */
    uint8_t quality;      /* sampling_quality_t */
} sensor_pm25_sample_t;

/* Configure PC8 push-pull output high (LED off) and TMR3 1 MHz. */
void sensor_pm25_init(void);
bool sensor_pm25_ready(void);

/* Force PC8 high using a short interrupt critical section.  Safe on cancel,
 * timeout, error and shutdown paths. */
void sensor_pm25_force_high(void);

void sensor_pm25_read(sensor_pm25_sample_t *out, uint32_t budget_ms);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_SENSOR_PM25_H */
