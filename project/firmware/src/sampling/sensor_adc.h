/*
 * Shared ADC2 service and TMR3 1 MHz timebase for route_car sampling.
 *
 * ADC2 is configured once at startup in independent, right-aligned,
 * single-channel, software-triggered mode with 28.5-cycle sampling.  Every
 * conversion holds the startup-created adc_mutex from channel select through
 * result read, waits at most 10 ms (or the remaining job budget) with
 * interrupts enabled, and releases the mutex on every return path.
 * PA4/ADC2_IN4 is MQ-2 and PA6/ADC2_IN6 is PM2.5.
 */
#ifndef ROUTE_CAR_SENSOR_ADC_H
#define ROUTE_CAR_SENSOR_ADC_H

#include <stdbool.h>
#include <stdint.h>

#include "at32f403a_407_adc.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SENSOR_ADC_INVALID 0xFFFFU
#define SENSOR_ADC_MAX_VALUE 4095U

typedef struct {
    uint32_t init_attempts;
    uint32_t init_failures;
    uint32_t reads;
    uint32_t ok_reads;
    uint32_t lock_timeouts;
    uint32_t conversion_timeouts;
    uint32_t invalid_channel;
    uint32_t mutex_acquires;
    uint32_t mutex_releases;
    uint32_t timer_faults;
} sensor_adc_stats_t;

/* Configure PC8 high/TMR3 1 MHz, PA4/PA6 analog, ADC2 and run calibration
 * with 20 ms timeouts.  A calibration timeout or stalled timebase marks ADC
 * unavailable and returns; the sampling service keeps running and reports
 * TIMEOUT quality. */
void sensor_adc_init(void);
bool sensor_adc_ready(void);

/* Default 50 ms lock / 10 ms conversion limits and internal sentinel. */
uint16_t sensor_adc_read(adc_channel_select_type channel);

/* Bounded by the remaining single-waypoint budget (ms).  Lock wait is capped
 * at min(50 ms, budget), conversion wait at min(10 ms, remaining budget). */
uint16_t sensor_adc_read_budget(adc_channel_select_type channel,
                                uint32_t budget_ms);

/*
 * Small locked-conversion session used by PM2.5 so the ADC mutex is acquired
 * and the channel selected BEFORE PC8 is driven low.  lock_channel() acquires
 * the shared adc_mutex with timeout and selects the channel; convert_locked()
 * triggers/waits/reads while the caller keeps the lock and applies the
 * conversion timeout; unlock() must be called on every successful lock path.
 */
bool sensor_adc_lock_channel(adc_channel_select_type channel,
                             uint32_t budget_ms);
uint16_t sensor_adc_convert_locked(void);
void sensor_adc_unlock(void);

void sensor_adc_get_stats(sensor_adc_stats_t *stats);

/* Shared TMR3 microsecond timebase (16-bit wrap-safe for <65 ms waits).
 * Delay returns false if the counter stalls beyond the CPU-clock-derived
 * loop bound, so callers can report TIMEOUT and restore PC8 high. */
void sensor_adc_timer_ensure_init(void);
uint16_t sensor_adc_timer_now_us(void);
bool sensor_adc_delay_us(uint32_t delay_us);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_SENSOR_ADC_H */
