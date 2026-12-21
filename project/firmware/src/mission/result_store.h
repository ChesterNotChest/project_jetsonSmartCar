/*
 * route_car fixed RAM result store: one summary, up to 128 sample records and
 * up to 256 trace records. The motion thread is the single writer; readers
 * copy small pages under short interrupt locks and format outside the lock.
 */
#ifndef ROUTE_CAR_RESULT_STORE_H
#define ROUTE_CAR_RESULT_STORE_H

#include <stdbool.h>
#include <stdint.h>

#include "mission/mission_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t timestamp_ms;
    int32_t x_mm;
    int32_t y_mm;
    int32_t heading_mdeg;
} trace_record_t;

/* 36-byte sample record defined by change 05 design section 4. */
typedef struct {
    uint32_t run_id;
    uint32_t timestamp_ms;
    int32_t x_mm;
    int32_t y_mm;
    int32_t heading_mdeg;
    int32_t pm_course_milli;
    int16_t gas_adc;
    int16_t gas_permille;
    int16_t pm_adc;
    uint8_t point_index;
    uint8_t gas_quality;
    uint8_t pm_quality;
    uint8_t flags; /* bit0 calibration, bits1-2 MQ2 formula, bits3-4 PM formula */
    uint8_t reserved[2];
} sample_record_t;

typedef struct {
    uint32_t run_id;
    uint32_t route_id;
    uint32_t route_crc;
    mission_state_t state;
    mission_fault_t fault;
    uint16_t reached_count;
    uint16_t sample_count;
    uint16_t trace_count;
    uint8_t records_truncated;
    uint32_t trace_interval_ms;
    uint32_t rx_overflow;
    uint32_t tx_dropped;
    uint32_t max_control_interval_us;
    uint32_t calibration_version;
    uint8_t valid; /* 1 when a result/run slot is present */
} result_summary_t;

/* Sample flags: course formulas and uncalibrated marker. */
#define SAMPLE_FLAG_CALIBRATED 0x01U
#define SAMPLE_FLAG_MQ2_FORMULA(course_ratio) (((course_ratio) & 0x03U) << 1)
#define SAMPLE_FLAG_PM_FORMULA(course_formula) (((course_formula) & 0x03U) << 3)
#define SAMPLE_FLAG_COURSE_UNCONFIGURED \
    (SAMPLE_FLAG_MQ2_FORMULA(1U) | SAMPLE_FLAG_PM_FORMULA(1U))

void result_store_init(void);
void result_store_reset(void);
void result_store_clear(void);

/* Starts a fresh result slot for a newly accepted run. */
void result_store_begin_run(uint32_t run_id, uint32_t route_id,
                            uint32_t route_crc, uint32_t calibration_version);

void result_store_set_state(mission_state_t state);
void result_store_set_fault(mission_fault_t fault);
void result_store_set_reached_count(uint16_t reached_count);
void result_store_set_calibration_version(uint32_t version);
void result_store_set_max_control_interval_us(uint32_t max_interval_us);
void result_store_mark_truncated(void);
void result_store_finalize(mission_state_t state, mission_fault_t fault,
                           uint16_t reached_count, uint32_t max_interval_us,
                           uint32_t rx_overflow, uint32_t tx_dropped);

/* Appends a trace point, compacting in place when 256 points are full. */
bool result_store_append_trace(uint32_t timestamp_ms, int32_t x_mm,
                               int32_t y_mm, int32_t heading_mdeg);
/* Replaces the latest trace point (or appends when empty), used at terminal
 * state so the final point equals the terminal estimated pose. */
bool result_store_update_last_trace(uint32_t timestamp_ms, int32_t x_mm,
                                    int32_t y_mm, int32_t heading_mdeg);
/* Terminal trace update: replaces the latest point when its timestamp or
 * pose is identical, otherwise appends (with the same 256-point compaction). */
bool result_store_terminal_trace(uint32_t timestamp_ms, int32_t x_mm,
                                 int32_t y_mm, int32_t heading_mdeg);

bool result_store_samples_full(void);
/* Returns false and sets records_truncated when 128 samples are already
 * stored; the existing records remain unchanged. */
bool result_store_append_sample(const sample_record_t *record);

uint32_t result_store_version(void);
bool result_store_has_result(void);
uint32_t result_store_current_run_id(void);
uint32_t result_store_replaced_run_id(void);

bool result_store_get_summary(result_summary_t *out);
uint32_t result_store_trace_count(void);
uint32_t result_store_sample_count(void);
uint32_t result_store_trace_interval_ms(void);

/* Stable page readers. limit must be 1..8. Returns false for out-of-range
 * offset/limit; out_count receives the number of records copied. */
bool result_store_read_trace_page(uint32_t offset, uint32_t limit,
                                  trace_record_t *out, uint32_t *out_count,
                                  uint32_t *out_total);
bool result_store_read_sample_page(uint32_t offset, uint32_t limit,
                                   sample_record_t *out, uint32_t *out_count,
                                   uint32_t *out_total);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_RESULT_STORE_H */
