#include "sampling_service.h"

#include <stddef.h>
#include <string.h>

#include "cmsis_os2.h"
#include "los_interrupt.h"
#include "platform/route_car_resources.h"
#include "sensor_adc.h"
#include "sensor_mq2.h"
#include "sensor_pm25.h"

static volatile bool s_initialized;
static volatile bool s_busy;
static volatile bool s_cancel_valid;
static volatile uint32_t s_cancel_run_id;
static volatile uint32_t s_cancel_job_seq;
static sampling_diagnostics_t s_diag;

static uint32_t elapsed_ms_since(uint32_t start_tick, uint32_t hz)
{
    uint32_t now = osKernelGetTickCount();
    uint32_t delta = now - start_tick;

    if (hz == 0U || hz == 1000U) {
        return delta;
    }
    return (uint32_t)(((uint64_t)delta * 1000ULL) / (uint64_t)hz);
}

static uint32_t remaining_budget_ms(uint32_t start_tick, uint32_t hz)
{
    uint32_t elapsed = elapsed_ms_since(start_tick, hz);

    return (elapsed >= SAMPLING_BUDGET_MS) ? 0U
                                           : (SAMPLING_BUDGET_MS - elapsed);
}

static bool cancel_check(uint32_t run_id, uint32_t job_seq)
{
    uint32_t state = LOS_IntLock();
    bool hit = s_cancel_valid && s_cancel_run_id == run_id &&
               s_cancel_job_seq == job_seq;

    LOS_IntRestore(state);
    return hit;
}

static void cancel_consume(uint32_t run_id, uint32_t job_seq)
{
    uint32_t state = LOS_IntLock();

    if (s_cancel_valid && s_cancel_run_id == run_id &&
        s_cancel_job_seq == job_seq) {
        s_cancel_valid = false;
    }
    LOS_IntRestore(state);
}

static void count_quality(uint8_t gas_quality, uint8_t pm_quality)
{
    if (gas_quality == (uint8_t)SAMPLING_QUALITY_OK) {
        s_diag.mq2_ok++;
    } else if (gas_quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT) {
        s_diag.mq2_timeout++;
    } else {
        s_diag.mq2_invalid++;
    }

    if (pm_quality == (uint8_t)SAMPLING_QUALITY_OK) {
        s_diag.pm25_ok++;
    } else if (pm_quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT) {
        s_diag.pm25_timeout++;
    } else {
        s_diag.pm25_invalid++;
    }
}

static int process_job(const sampling_job_t *job)
{
    uint32_t start_tick;
    uint32_t hz;
    uint32_t duration_ms;
    uint32_t state;
    bool cancelled = false;
    bool budget_expired = false;
    uint32_t rem;
    uint32_t elapsed;
    osMessageQueueId_t result_q;
    bool published = false;
    sampling_result_t result;
    sensor_mq2_sample_t gas;
    sensor_pm25_sample_t pm;

    gas.adc = -1;
    gas.permille = -1;
    gas.quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;
    pm.adc = -1;
    pm.course_milli = -1;
    pm.quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;

    memset(&result, 0, sizeof(result));
    result.run_id = job->run_id;
    result.job_seq = job->job_seq;
    result.point_index = job->point_index;
    result.gas_adc = -1;
    result.gas_permille = -1;
    result.gas_quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;
    result.pm_adc = -1;
    result.pm_course_milli = -1;
    result.pm_quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;
    result.fault_token = (uint8_t)SAMPLING_FAULT_NONE;

    start_tick = osKernelGetTickCount();
    hz = osKernelGetTickFreq();

    state = LOS_IntLock();
    s_busy = true;
    s_diag.last_run_id = job->run_id;
    s_diag.last_job_seq = job->job_seq;
    s_diag.last_timestamp_ms = job->timestamp_ms;
    s_diag.last_point_index = job->point_index;
    s_diag.last_cancelled = 0U;
    s_diag.last_job_valid = 1U;
    LOS_IntRestore(state);

    if (cancel_check(job->run_id, job->job_seq)) {
        cancelled = true;
    }

    if (!cancelled) {
        rem = remaining_budget_ms(start_tick, hz);
        if (rem == 0U) {
            budget_expired = true;
        } else {
            sensor_mq2_read(&gas, rem);
            elapsed = elapsed_ms_since(start_tick, hz);
            if (elapsed > SAMPLING_BUDGET_MS) {
                budget_expired = true;
                gas.adc = -1;
                gas.permille = -1;
                gas.quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;
            }
        }
    }

    if (cancel_check(job->run_id, job->job_seq)) {
        cancelled = true;
    }

    if (!cancelled) {
        rem = remaining_budget_ms(start_tick, hz);
        if (rem == 0U) {
            budget_expired = true;
        } else {
            sensor_pm25_read(&pm, rem);
            elapsed = elapsed_ms_since(start_tick, hz);
            if (elapsed > SAMPLING_BUDGET_MS) {
                budget_expired = true;
                pm.adc = -1;
                pm.course_milli = -1;
                pm.quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;
            }
        }
    }

    if (cancel_check(job->run_id, job->job_seq)) {
        cancelled = true;
    }

    duration_ms = elapsed_ms_since(start_tick, hz);

    if (cancelled) {
        sensor_pm25_force_high();
        cancel_consume(job->run_id, job->job_seq);
        state = LOS_IntLock();
        s_diag.jobs_cancelled++;
        s_diag.last_cancelled = 1U;
        s_diag.last_duration_ms = duration_ms;
        if (duration_ms > s_diag.max_duration_ms) {
            s_diag.max_duration_ms = duration_ms;
        }
        s_diag.last_gas_adc = -1;
        s_diag.last_gas_permille = -1;
        s_diag.last_pm_adc = -1;
        s_diag.last_pm_course_milli = -1;
        s_diag.last_gas_quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;
        s_diag.last_pm_quality = (uint8_t)SAMPLING_QUALITY_TIMEOUT;
        s_diag.last_fault_token = (uint8_t)SAMPLING_FAULT_NONE;
        s_busy = false;
        LOS_IntRestore(state);
        return 1;
    }

    result.gas_adc = gas.adc;
    result.gas_permille = gas.permille;
    result.gas_quality = gas.quality;
    result.pm_adc = pm.adc;
    result.pm_course_milli = pm.course_milli;
    result.pm_quality = pm.quality;
    result.fault_token =
        (uint8_t)sampling_fault_from_quality(gas.quality, pm.quality);

    result_q = route_car_sample_result_queue();
    if (result_q != NULL) {
        published =
            (osMessageQueuePut(result_q, &result, 0U, 0U) == osOK);
    }

    state = LOS_IntLock();
    s_diag.jobs_completed++;
    if (budget_expired) {
        s_diag.budget_timeouts++;
    }
    count_quality(gas.quality, pm.quality);
    if (published) {
        s_diag.results_published++;
    } else {
        s_diag.results_dropped++;
    }
    s_diag.last_duration_ms = duration_ms;
    if (duration_ms > s_diag.max_duration_ms) {
        s_diag.max_duration_ms = duration_ms;
    }
    s_diag.last_gas_adc = result.gas_adc;
    s_diag.last_gas_permille = result.gas_permille;
    s_diag.last_pm_adc = result.pm_adc;
    s_diag.last_pm_course_milli = result.pm_course_milli;
    s_diag.last_gas_quality = result.gas_quality;
    s_diag.last_pm_quality = result.pm_quality;
    s_diag.last_fault_token = result.fault_token;
    s_diag.last_result_valid = published ? 1U : 0U;
    s_busy = false;
    LOS_IntRestore(state);

    return 1;
}

int sampling_service_step(uint32_t timeout_ms)
{
    osMessageQueueId_t job_q;
    osStatus_t status;
    uint32_t timeout_ticks;
    sampling_job_t job;

    if (!s_initialized) {
        return SAMPLING_ERR_NOT_INITIALIZED;
    }
    job_q = route_car_sample_job_queue();
    if (job_q == NULL) {
        return SAMPLING_ERR_QUEUE;
    }

    memset(&job, 0, sizeof(job));
    timeout_ticks = (timeout_ms == 0U) ? 0U
                                       : route_car_ms_to_ticks(timeout_ms);
    status = osMessageQueueGet(job_q, &job, NULL, timeout_ticks);
    if (status == osErrorTimeout || status == osErrorResource) {
        return 0;
    }
    if (status != osOK) {
        return SAMPLING_ERR_QUEUE;
    }
    return process_job(&job);
}

int route_car_sampling_init(void)
{
    osMessageQueueId_t job_q;
    osMessageQueueId_t result_q;
    osMutexId_t mutex;

    if (s_initialized) {
        return 0;
    }
    job_q = route_car_sample_job_queue();
    result_q = route_car_sample_result_queue();
    mutex = route_car_adc_mutex();
    if (job_q == NULL || result_q == NULL || mutex == NULL) {
        return -1;
    }
    if (osMessageQueueGetMsgSize(job_q) < sizeof(sampling_job_t) ||
        osMessageQueueGetMsgSize(result_q) < sizeof(sampling_result_t)) {
        return -1;
    }

    memset(&s_diag, 0, sizeof(s_diag));
    s_cancel_valid = false;
    s_cancel_run_id = 0U;
    s_cancel_job_seq = 0U;
    s_busy = false;

    sensor_pm25_init();
    sensor_adc_init();

    s_initialized = true;
    s_diag.initialized = 1U;
    return 0;
}

void route_car_sampling_thread_body(void)
{
    int rc;

    if (!s_initialized) {
        (void)route_car_sampling_init();
    }
    for (;;) {
        rc = sampling_service_step(100U);
        if (rc < 0) {
            osDelay(route_car_ms_to_ticks(10U));
        }
    }
}

int sampling_request(const sampling_job_t *job)
{
    osMessageQueueId_t job_q;
    osStatus_t status;
    uint32_t state;

    if (job == NULL) {
        state = LOS_IntLock();
        s_diag.jobs_requested++;
        s_diag.jobs_rejected++;
        LOS_IntRestore(state);
        return SAMPLING_ERR_ARGUMENT;
    }
    if (!s_initialized) {
        state = LOS_IntLock();
        s_diag.jobs_requested++;
        s_diag.jobs_rejected++;
        LOS_IntRestore(state);
        return SAMPLING_ERR_NOT_INITIALIZED;
    }
    job_q = route_car_sample_job_queue();
    if (job_q == NULL) {
        state = LOS_IntLock();
        s_diag.jobs_requested++;
        s_diag.jobs_rejected++;
        LOS_IntRestore(state);
        return SAMPLING_ERR_QUEUE;
    }

    status = osMessageQueuePut(job_q, job, 0U, 0U);
    state = LOS_IntLock();
    s_diag.jobs_requested++;
    if (status == osOK) {
        s_diag.jobs_accepted++;
    } else {
        s_diag.jobs_rejected++;
    }
    LOS_IntRestore(state);

    if (status == osOK) {
        return SAMPLING_OK;
    }
    if (status == osErrorTimeout || status == osErrorResource) {
        return SAMPLING_ERR_QUEUE_FULL;
    }
    return SAMPLING_ERR_QUEUE;
}

int sampling_poll_result(sampling_result_t *out)
{
    osMessageQueueId_t result_q;
    osStatus_t status;

    if (out == NULL) {
        return SAMPLING_ERR_ARGUMENT;
    }
    if (!s_initialized) {
        return SAMPLING_ERR_NOT_INITIALIZED;
    }
    result_q = route_car_sample_result_queue();
    if (result_q == NULL) {
        return SAMPLING_ERR_QUEUE;
    }
    status = osMessageQueueGet(result_q, out, NULL, 0U);
    if (status == osOK) {
        return 1;
    }
    if (status == osErrorTimeout || status == osErrorResource) {
        return 0;
    }
    return SAMPLING_ERR_QUEUE;
}

void sampling_cancel(uint32_t run_id, uint32_t job_seq)
{
    uint32_t state = LOS_IntLock();

    s_cancel_run_id = run_id;
    s_cancel_job_seq = job_seq;
    s_cancel_valid = true;
    LOS_IntRestore(state);
}

int sampling_get_diagnostics(sampling_diagnostics_t *out)
{
    uint32_t state;
    sensor_adc_stats_t adc;

    if (out == NULL) {
        return -1;
    }
    state = LOS_IntLock();
    *out = s_diag;
    LOS_IntRestore(state);

    sensor_adc_get_stats(&adc);
    out->adc_reads = adc.reads;
    out->adc_lock_timeouts = adc.lock_timeouts;
    out->adc_conversion_timeouts = adc.conversion_timeouts;
    out->adc_init_failures = adc.init_failures;
    out->initialized = s_initialized ? 1U : 0U;
    out->adc_ready = sensor_adc_ready() ? 1U : 0U;
    out->pm25_ready = sensor_pm25_ready() ? 1U : 0U;
    out->busy = s_busy ? 1U : 0U;
    return 0;
}

void sampling_reset_diagnostics(void)
{
    uint32_t state = LOS_IntLock();

    memset(&s_diag, 0, sizeof(s_diag));
    s_diag.initialized = s_initialized ? 1U : 0U;
    s_diag.busy = s_busy ? 1U : 0U;
    LOS_IntRestore(state);
}

bool sampling_is_initialized(void)
{
    return s_initialized;
}

bool sampling_is_busy(void)
{
    return s_busy;
}

sampling_fault_token_t sampling_fault_from_quality(uint8_t gas_quality,
                                                   uint8_t pm_quality)
{
    if (gas_quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT ||
        pm_quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT) {
        return SAMPLING_FAULT_SAMPLE_TIMEOUT;
    }
    if (gas_quality != (uint8_t)SAMPLING_QUALITY_OK ||
        pm_quality != (uint8_t)SAMPLING_QUALITY_OK) {
        return SAMPLING_FAULT_SAMPLE_INVALID;
    }
    return SAMPLING_FAULT_NONE;
}
