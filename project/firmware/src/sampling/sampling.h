/*
 * route_car waypoint sampling public interface (change 05).
 *
 * Mission/task layer (04) exchanges fixed 48-byte job/result messages with the
 * sampling worker thread through the startup-created sample_job_q and
 * sample_result_q (4 entries each).  All fields below are plain integers; the
 * mission layer owns run/point/job_seq matching and late-result rejection.
 *
 * Only the sampling worker thread touches ADC2.  Other modules must use
 * sampling_request()/sampling_poll_result()/sampling_cancel() and read cached
 * counters through sampling_get_diagnostics(); they must not call sensor
 * drivers or program ADC2 directly.
 */
#ifndef ROUTE_CAR_SAMPLING_H
#define ROUTE_CAR_SAMPLING_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The fixed platform resource table allocates 4 x 48 byte queues. */
#define SAMPLING_JOB_QUEUE_COUNT 4U
#define SAMPLING_RESULT_QUEUE_COUNT 4U
#define SAMPLING_JOB_MAX_BYTES 48U
#define SAMPLING_RESULT_MAX_BYTES 48U

/* Single waypoint sampling budget and ADC bounds (contracts.md section 6). */
#define SAMPLING_BUDGET_MS 1000U
#define SAMPLING_ADC_LOCK_TIMEOUT_MS 50U
#define SAMPLING_ADC_CONVERSION_TIMEOUT_MS 10U
#define SAMPLING_ADC_CALIBRATION_TIMEOUT_MS 20U
#define SAMPLING_ADC_MAX_RAW 4095U
#define SAMPLING_ADC_INVALID_RAW 0xFFFFU

/* Board wiring fixed by the 01 resource table. */
#define SAMPLING_GAS_ADC_CHANNEL 4U   /* PA4 / ADC2_IN4, MQ-2 */
#define SAMPLING_PM25_ADC_CHANNEL 6U  /* PA6 / ADC2_IN6, PM2.5 */

/* Course formula identifiers and calibration state for result flags. */
#define SAMPLING_FORMULA_GAS_ID 1U    /* MQ2_ADC_RATIO_V1, unit % */
#define SAMPLING_FORMULA_PM25_ID 1U   /* PM25_COURSE_V1, unit ug/m3 */
#define SAMPLING_COURSE_CALIBRATED 0U /* course_uncalibrated */

typedef enum {
    SAMPLING_QUALITY_OK = 0,
    SAMPLING_QUALITY_TIMEOUT = 1,
    SAMPLING_QUALITY_INVALID = 2,
} sampling_quality_t;

typedef enum {
    SAMPLING_FAULT_NONE = 0,
    SAMPLING_FAULT_SAMPLE_TIMEOUT = 1,
    SAMPLING_FAULT_SAMPLE_INVALID = 2,
    SAMPLING_FAULT_SAMPLE_CAPACITY = 3,
} sampling_fault_token_t;

/* Aliases kept for callers that spell the fault token without SAMPLE_. */
#define SAMPLING_FAULT_TIMEOUT SAMPLING_FAULT_SAMPLE_TIMEOUT
#define SAMPLING_FAULT_INVALID SAMPLING_FAULT_SAMPLE_INVALID
#define SAMPLING_FAULT_CAPACITY SAMPLING_FAULT_SAMPLE_CAPACITY

/* Request result codes. */
#define SAMPLING_OK 0
#define SAMPLING_ERR_ARGUMENT (-1)
#define SAMPLING_ERR_NOT_INITIALIZED (-2)
#define SAMPLING_ERR_QUEUE_FULL (-3)
#define SAMPLING_ERR_QUEUE (-4)

/*
 * 04 -> 05 job message.  Exactly 48 bytes so it can be copied directly by
 * sample_job_q (4 x 48 bytes) with no runtime allocation or resizing.
 */
typedef struct {
    uint32_t run_id;
    uint32_t job_seq;
    uint32_t timestamp_ms;   /* relative to EXECUTE countdown start */
    int32_t x_mm;
    int32_t y_mm;
    int32_t heading_mdeg;
    uint8_t point_index;     /* 0..31 route waypoint index */
    uint8_t reserved[23];    /* zero-filled by producer */
} sampling_job_t;

/*
 * 05 -> 04 result message.  Exactly 48 bytes for sample_result_q.
 * Invalid readings use -1 with quality TIMEOUT/INVALID.  Negative PM2.5
 * course conversion (raw=0 -> -100) is retained and marked INVALID.
 */
typedef struct {
    uint32_t run_id;
    uint32_t job_seq;
    int32_t pm_course_milli;  /* 170 * raw - 100, unit 0.001 ug/m3 */
    int16_t gas_adc;          /* raw 0..4095 or -1 */
    int16_t gas_permille;     /* (raw*1000+2047)/4095 or -1 */
    int16_t pm_adc;           /* raw 0..4095 or -1 */
    uint8_t point_index;
    uint8_t gas_quality;      /* sampling_quality_t */
    uint8_t pm_quality;       /* sampling_quality_t */
    uint8_t fault_token;      /* sampling_fault_token_t */
    uint8_t reserved[26];     /* zero-filled by producer */
} sampling_result_t;

typedef char sampling_job_size_must_be_48[
    (sizeof(sampling_job_t) == SAMPLING_JOB_MAX_BYTES) ? 1 : -1];
typedef char sampling_result_size_must_be_48[
    (sizeof(sampling_result_t) == SAMPLING_RESULT_MAX_BYTES) ? 1 : -1];

/*
 * Cached diagnostics snapshot.  sampling_get_diagnostics() only copies cached
 * counters/last values and cached ADC stats; it never starts, selects or waits
 * on an ADC conversion and is safe for the command/status thread to call.
 */
typedef struct {
    uint32_t jobs_requested;
    uint32_t jobs_accepted;
    uint32_t jobs_rejected;
    uint32_t jobs_completed;
    uint32_t jobs_cancelled;
    uint32_t results_published;
    uint32_t results_dropped;
    uint32_t budget_timeouts;
    uint32_t mq2_ok;
    uint32_t mq2_timeout;
    uint32_t mq2_invalid;
    uint32_t pm25_ok;
    uint32_t pm25_timeout;
    uint32_t pm25_invalid;
    uint32_t adc_reads;
    uint32_t adc_lock_timeouts;
    uint32_t adc_conversion_timeouts;
    uint32_t adc_init_failures;
    uint32_t last_run_id;
    uint32_t last_job_seq;
    uint32_t last_timestamp_ms;
    uint32_t last_duration_ms;
    uint32_t max_duration_ms;
    int32_t last_pm_course_milli;
    int16_t last_gas_adc;
    int16_t last_gas_permille;
    int16_t last_pm_adc;
    uint8_t last_point_index;
    uint8_t last_gas_quality;
    uint8_t last_pm_quality;
    uint8_t last_fault_token;
    uint8_t initialized;
    uint8_t adc_ready;
    uint8_t pm25_ready;
    uint8_t busy;
    uint8_t last_job_valid;
    uint8_t last_result_valid;
    uint8_t last_cancelled;
    uint8_t reserved;
} sampling_diagnostics_t;

/* Strong hooks installed by sampling_service.c (platform/route_car_hooks.h). */
int route_car_sampling_init(void);
void route_car_sampling_thread_body(void);

/*
 * Queue one job for the sampling worker (non-blocking, bounded).
 * Returns SAMPLING_OK, or a negative SAMPLING_ERR_* code.  A full queue does
 * not block the motion thread; the caller applies its own policy/timeout.
 */
int sampling_request(const sampling_job_t *job);

/*
 * Dequeue one completed result without blocking.
 * Returns 1 and fills *out when a result was available, 0 when empty, or a
 * negative SAMPLING_ERR_* code.  The caller checks run_id/point_index/job_seq
 * and its own 1000 ms dispatch deadline; stale/late results are discarded by
 * the task layer.
 */
int sampling_poll_result(sampling_result_t *out);

/*
 * Mark a specific (run_id, job_seq) tuple cancelled.  The worker checks the
 * token at safe points, restores PC8 high, and drops the result.  A matching
 * job still waiting in the queue is discarded when dequeued.  Call from the
 * motion/command thread on STOP, timeout, or run replacement.
 */
void sampling_cancel(uint32_t run_id, uint32_t job_seq);

/* Copy a cached diagnostics snapshot.  Returns 0 on success, -1 if out==NULL. */
int sampling_get_diagnostics(sampling_diagnostics_t *out);

/* Clear cached counters (keeps initialized/hardware state). */
void sampling_reset_diagnostics(void);

bool sampling_is_initialized(void);
bool sampling_is_busy(void);

/* Map two sensor qualities to the contract sampling fault token. */
sampling_fault_token_t sampling_fault_from_quality(uint8_t gas_quality,
                                                   uint8_t pm_quality);

/*
 * Test-build only injection hooks (compile with -DROUTE_CAR_TEST_HOOKS for
 * the separate test image; the release build must not define the macro so
 * these symbols/strings are absent from the release ELF).
 */
#ifdef ROUTE_CAR_TEST_HOOKS
void route_car_test_sampling_set_adc_timeout(bool enable);
void route_car_test_sampling_set_adc_raw(uint8_t channel, uint16_t raw,
                                         bool enable);
#endif

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_SAMPLING_H */
