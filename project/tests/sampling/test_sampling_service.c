#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sampling.h"
#include "sampling_service.h"
#include "sampling_stubs.h"
#include "platform/route_car_resources.h"
#include "sensor_adc.h"
#include "sensor_mq2.h"
#include "sensor_pm25.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            exit(1);                                                          \
        }                                                                     \
    } while (0)

typedef struct {
    int16_t adc;
    int16_t permille;
    uint8_t quality;
    uint32_t advance_ms;
} fake_gas_cfg_t;

typedef struct {
    int16_t adc;
    int32_t course_milli;
    uint8_t quality;
    uint32_t advance_ms;
} fake_pm_cfg_t;

static fake_gas_cfg_t g_gas_cfg;
static fake_pm_cfg_t g_pm_cfg;
static sensor_adc_stats_t g_adc_stats;

static int g_adc_init_calls;
static int g_pm25_init_calls;
static int g_force_high_calls;
static bool g_adc_ready = true;
static bool g_pm25_ready = true;

static uint32_t g_mq2_calls;
static uint32_t g_pm25_calls;
static uint32_t g_last_mq2_budget;
static uint32_t g_last_pm_budget;
static bool g_cancel_in_pm;
static uint32_t g_current_run;
static uint32_t g_current_seq;
static bool g_check_busy;
static uint32_t g_busy_seen;
static uint32_t g_busy_job_seq;

void sensor_adc_init(void)
{
    g_adc_init_calls++;
    g_adc_ready = true;
}

bool sensor_adc_ready(void)
{
    return g_adc_ready;
}

void sensor_adc_get_stats(sensor_adc_stats_t *stats)
{
    if (stats != NULL) {
        *stats = g_adc_stats;
    }
}

void sensor_pm25_init(void)
{
    g_pm25_init_calls++;
}

bool sensor_pm25_ready(void)
{
    return g_pm25_ready;
}

void sensor_pm25_force_high(void)
{
    g_force_high_calls++;
}

void sensor_mq2_read(sensor_mq2_sample_t *out, uint32_t budget_ms)
{
    g_mq2_calls++;
    g_last_mq2_budget = budget_ms;
    if (g_check_busy) {
        sampling_diagnostics_t d;
        CHECK(sampling_get_diagnostics(&d) == 0);
        if (d.busy) {
            g_busy_seen++;
            g_busy_job_seq = d.last_job_seq;
        }
    }
    if (g_gas_cfg.advance_ms > 0U) {
        stub_advance_ms(g_gas_cfg.advance_ms);
    }
    out->adc = g_gas_cfg.adc;
    out->permille = g_gas_cfg.permille;
    out->quality = g_gas_cfg.quality;
}

void sensor_pm25_read(sensor_pm25_sample_t *out, uint32_t budget_ms)
{
    g_pm25_calls++;
    g_last_pm_budget = budget_ms;
    if (g_cancel_in_pm) {
        sampling_cancel(g_current_run, g_current_seq);
    }
    if (g_pm_cfg.advance_ms > 0U) {
        stub_advance_ms(g_pm_cfg.advance_ms);
    }
    out->adc = g_pm_cfg.adc;
    out->course_milli = g_pm_cfg.course_milli;
    out->quality = g_pm_cfg.quality;
}

static void reset_fake_runtime(void)
{
    g_gas_cfg.adc = 2048;
    g_gas_cfg.permille = 500;
    g_gas_cfg.quality = (uint8_t)SAMPLING_QUALITY_OK;
    g_gas_cfg.advance_ms = 0U;
    g_pm_cfg.adc = 100;
    g_pm_cfg.course_milli = 16900;
    g_pm_cfg.quality = (uint8_t)SAMPLING_QUALITY_OK;
    g_pm_cfg.advance_ms = 0U;
    memset(&g_adc_stats, 0, sizeof(g_adc_stats));
    g_adc_ready = true;
    g_pm25_ready = true;
    g_mq2_calls = 0U;
    g_pm25_calls = 0U;
    g_last_mq2_budget = 0U;
    g_last_pm_budget = 0U;
    g_cancel_in_pm = false;
    g_current_run = 0U;
    g_current_seq = 0U;
    g_check_busy = false;
    g_busy_seen = 0U;
    g_busy_job_seq = 0U;
    sampling_reset_diagnostics();
}

static sampling_job_t make_job(uint32_t run_id, uint32_t seq, uint8_t point)
{
    sampling_job_t job;

    memset(&job, 0, sizeof(job));
    job.run_id = run_id;
    job.job_seq = seq;
    job.timestamp_ms = 5200U;
    job.x_mm = 0;
    job.y_mm = 800;
    job.heading_mdeg = 90000;
    job.point_index = point;
    return job;
}

static void test_happy_path(void)
{
    sampling_job_t job = make_job(0x11223344U, 7U, 2U);
    sampling_result_t res;
    sampling_diagnostics_t d;

    reset_fake_runtime();
    g_check_busy = true;
    g_adc_stats.reads = 5U;
    g_adc_stats.lock_timeouts = 1U;
    g_adc_stats.conversion_timeouts = 2U;
    g_adc_stats.init_failures = 0U;

    /* No sensor activity before the task layer dispatches a settled waypoint. */
    CHECK(sampling_service_step(0U) == 0);
    CHECK(g_mq2_calls == 0U);
    CHECK(g_pm25_calls == 0U);

    CHECK(sampling_request(&job) == SAMPLING_OK);
    CHECK(stub_os_queue_item_count(route_car_sample_job_queue()) == 1U);
    CHECK(g_mq2_calls == 0U);
    CHECK(sampling_service_step(0U) == 1);
    CHECK(g_mq2_calls == 1U);
    CHECK(g_pm25_calls == 1U);
    CHECK(g_last_mq2_budget == SAMPLING_BUDGET_MS);
    CHECK(g_last_pm_budget == SAMPLING_BUDGET_MS);
    CHECK(g_busy_seen == 1U);
    CHECK(g_busy_job_seq == 7U);
    CHECK(!sampling_is_busy());
    CHECK(stub_os_queue_item_count(route_car_sample_job_queue()) == 0U);

    memset(&res, 0xAA, sizeof(res));
    CHECK(sampling_poll_result(&res) == 1);
    CHECK(res.run_id == 0x11223344U);
    CHECK(res.job_seq == 7U);
    CHECK(res.point_index == 2U);
    CHECK(res.gas_adc == 2048);
    CHECK(res.gas_permille == 500);
    CHECK(res.gas_quality == (uint8_t)SAMPLING_QUALITY_OK);
    CHECK(res.pm_adc == 100);
    CHECK(res.pm_course_milli == 16900);
    CHECK(res.pm_quality == (uint8_t)SAMPLING_QUALITY_OK);
    CHECK(res.fault_token == (uint8_t)SAMPLING_FAULT_NONE);
    CHECK(sampling_poll_result(&res) == 0);

    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.jobs_requested == 1U);
    CHECK(d.jobs_accepted == 1U);
    CHECK(d.jobs_rejected == 0U);
    CHECK(d.jobs_completed == 1U);
    CHECK(d.jobs_cancelled == 0U);
    CHECK(d.results_published == 1U);
    CHECK(d.results_dropped == 0U);
    CHECK(d.budget_timeouts == 0U);
    CHECK(d.mq2_ok == 1U);
    CHECK(d.pm25_ok == 1U);
    CHECK(d.adc_reads == 5U);
    CHECK(d.adc_lock_timeouts == 1U);
    CHECK(d.adc_conversion_timeouts == 2U);
    CHECK(d.last_run_id == 0x11223344U);
    CHECK(d.last_job_seq == 7U);
    CHECK(d.last_timestamp_ms == 5200U);
    CHECK(d.last_point_index == 2U);
    CHECK(d.last_gas_adc == 2048);
    CHECK(d.last_gas_permille == 500);
    CHECK(d.last_pm_adc == 100);
    CHECK(d.last_pm_course_milli == 16900);
    CHECK(d.last_gas_quality == (uint8_t)SAMPLING_QUALITY_OK);
    CHECK(d.last_pm_quality == (uint8_t)SAMPLING_QUALITY_OK);
    CHECK(d.last_fault_token == (uint8_t)SAMPLING_FAULT_NONE);
    CHECK(d.last_job_valid == 1U);
    CHECK(d.last_result_valid == 1U);
    CHECK(d.last_cancelled == 0U);
    CHECK(d.busy == 0U);
    CHECK(d.initialized == 1U);
    CHECK(d.adc_ready == 1U);
    CHECK(d.pm25_ready == 1U);
    CHECK(d.max_duration_ms >= d.last_duration_ms);
}

static void run_quality_case(uint8_t gas_q, uint8_t pm_q,
                             sampling_fault_token_t expected_fault,
                             uint8_t expected_result_fault)
{
    sampling_job_t job = make_job(1U, 10U, 0U);
    sampling_result_t res;

    reset_fake_runtime();
    g_gas_cfg.quality = gas_q;
    if (gas_q != (uint8_t)SAMPLING_QUALITY_OK) {
        g_gas_cfg.adc = -1;
        g_gas_cfg.permille = -1;
    }
    g_pm_cfg.quality = pm_q;
    if (pm_q != (uint8_t)SAMPLING_QUALITY_OK) {
        g_pm_cfg.adc = -1;
        g_pm_cfg.course_milli = -1;
    }
    CHECK(sampling_fault_from_quality(gas_q, pm_q) == expected_fault);
    CHECK(sampling_request(&job) == SAMPLING_OK);
    CHECK(sampling_service_step(0U) == 1);
    CHECK(sampling_poll_result(&res) == 1);
    CHECK(res.gas_quality == gas_q);
    CHECK(res.pm_quality == pm_q);
    CHECK(res.fault_token == expected_result_fault);
    if (gas_q == (uint8_t)SAMPLING_QUALITY_OK) {
        CHECK(res.gas_adc == 2048);
        CHECK(res.gas_permille == 500);
    } else {
        CHECK(res.gas_adc == -1);
        CHECK(res.gas_permille == -1);
    }
    if (pm_q == (uint8_t)SAMPLING_QUALITY_OK) {
        CHECK(res.pm_adc == 100);
        CHECK(res.pm_course_milli == 16900);
    } else {
        CHECK(res.pm_adc == -1);
        CHECK(res.pm_course_milli == -1);
    }
}

static void test_quality_and_fault_mapping(void)
{
    sampling_diagnostics_t d;

    run_quality_case((uint8_t)SAMPLING_QUALITY_OK,
                     (uint8_t)SAMPLING_QUALITY_TIMEOUT,
                     SAMPLING_FAULT_SAMPLE_TIMEOUT,
                     (uint8_t)SAMPLING_FAULT_SAMPLE_TIMEOUT);
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.mq2_ok == 1U);
    CHECK(d.pm25_timeout == 1U);
    CHECK(d.last_gas_quality == (uint8_t)SAMPLING_QUALITY_OK);
    CHECK(d.last_pm_quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);

    run_quality_case((uint8_t)SAMPLING_QUALITY_TIMEOUT,
                     (uint8_t)SAMPLING_QUALITY_INVALID,
                     SAMPLING_FAULT_SAMPLE_TIMEOUT,
                     (uint8_t)SAMPLING_FAULT_SAMPLE_TIMEOUT);

    run_quality_case((uint8_t)SAMPLING_QUALITY_INVALID,
                     (uint8_t)SAMPLING_QUALITY_OK,
                     SAMPLING_FAULT_SAMPLE_INVALID,
                     (uint8_t)SAMPLING_FAULT_SAMPLE_INVALID);

    run_quality_case((uint8_t)SAMPLING_QUALITY_INVALID,
                     (uint8_t)SAMPLING_QUALITY_INVALID,
                     SAMPLING_FAULT_SAMPLE_INVALID,
                     (uint8_t)SAMPLING_FAULT_SAMPLE_INVALID);

    run_quality_case((uint8_t)SAMPLING_QUALITY_OK,
                     (uint8_t)SAMPLING_QUALITY_OK,
                     SAMPLING_FAULT_NONE,
                     (uint8_t)SAMPLING_FAULT_NONE);
}

static void test_budget_expiry(void)
{
    sampling_job_t job = make_job(2U, 21U, 1U);
    sampling_result_t res;
    sampling_diagnostics_t d;

    /* MQ-2 finishes near the budget, PM2.5 runs past 1000 ms -> TIMEOUT. */
    reset_fake_runtime();
    g_gas_cfg.advance_ms = 900U;
    g_pm_cfg.advance_ms = 200U;
    CHECK(sampling_request(&job) == SAMPLING_OK);
    CHECK(sampling_service_step(0U) == 1);
    CHECK(g_mq2_calls == 1U);
    CHECK(g_pm25_calls == 1U);
    CHECK(g_last_mq2_budget == 1000U);
    CHECK(g_last_pm_budget == 100U);
    CHECK(sampling_poll_result(&res) == 1);
    CHECK(res.gas_adc == 2048);
    CHECK(res.gas_permille == 500);
    CHECK(res.gas_quality == (uint8_t)SAMPLING_QUALITY_OK);
    CHECK(res.pm_adc == -1);
    CHECK(res.pm_course_milli == -1);
    CHECK(res.pm_quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(res.fault_token == (uint8_t)SAMPLING_FAULT_SAMPLE_TIMEOUT);
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.budget_timeouts == 1U);
    CHECK(d.mq2_ok == 1U);
    CHECK(d.pm25_timeout == 1U);
    CHECK(d.last_duration_ms >= 1100U);
    CHECK(d.max_duration_ms >= 1100U);

    /* MQ-2 itself consumes the whole budget: PM2.5 is never started. */
    reset_fake_runtime();
    g_gas_cfg.advance_ms = 1100U;
    CHECK(sampling_request(&job) == SAMPLING_OK);
    CHECK(sampling_service_step(0U) == 1);
    CHECK(g_mq2_calls == 1U);
    CHECK(g_pm25_calls == 0U);
    CHECK(sampling_poll_result(&res) == 1);
    CHECK(res.gas_adc == -1);
    CHECK(res.gas_permille == -1);
    CHECK(res.gas_quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(res.pm_adc == -1);
    CHECK(res.pm_course_milli == -1);
    CHECK(res.pm_quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(res.fault_token == (uint8_t)SAMPLING_FAULT_SAMPLE_TIMEOUT);
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.budget_timeouts == 1U);
    CHECK(d.mq2_timeout == 1U);
    CHECK(d.pm25_timeout == 1U);

    /* Already running past the budget: next sensor is skipped as TIMEOUT. */
    reset_fake_runtime();
    g_gas_cfg.advance_ms = 1000U;
    CHECK(sampling_request(&job) == SAMPLING_OK);
    CHECK(sampling_service_step(0U) == 1);
    CHECK(g_mq2_calls == 1U);
    CHECK(g_pm25_calls == 0U);
    CHECK(sampling_poll_result(&res) == 1);
    CHECK(res.gas_quality == (uint8_t)SAMPLING_QUALITY_OK);
    CHECK(res.pm_quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(res.fault_token == (uint8_t)SAMPLING_FAULT_SAMPLE_TIMEOUT);
}

static void test_cancellation(void)
{
    sampling_job_t job = make_job(3U, 31U, 4U);
    sampling_result_t res;
    sampling_diagnostics_t d;
    uint32_t force0;

    /* Cancel before the worker dequeues: queued job is skipped. */
    reset_fake_runtime();
    CHECK(sampling_request(&job) == SAMPLING_OK);
    sampling_cancel(job.run_id, job.job_seq);
    force0 = (uint32_t)g_force_high_calls;
    CHECK(sampling_service_step(0U) == 1);
    CHECK(g_mq2_calls == 0U);
    CHECK(g_pm25_calls == 0U);
    CHECK((uint32_t)g_force_high_calls == force0 + 1U);
    CHECK(sampling_poll_result(&res) == 0);
    CHECK(!sampling_is_busy());
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.jobs_cancelled == 1U);
    CHECK(d.jobs_completed == 0U);
    CHECK(d.results_published == 0U);
    CHECK(d.last_cancelled == 1U);
    CHECK(d.last_result_valid == 0U);

    /* Cancel arriving during PM2.5 sampling: result dropped, PC8 forced high. */
    reset_fake_runtime();
    g_cancel_in_pm = true;
    g_current_run = job.run_id;
    g_current_seq = job.job_seq;
    force0 = (uint32_t)g_force_high_calls;
    CHECK(sampling_request(&job) == SAMPLING_OK);
    CHECK(sampling_service_step(0U) == 1);
    CHECK(g_mq2_calls == 1U);
    CHECK(g_pm25_calls == 1U);
    CHECK((uint32_t)g_force_high_calls == force0 + 1U);
    CHECK(sampling_poll_result(&res) == 0);
    CHECK(!sampling_is_busy());
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.jobs_cancelled == 1U);
    CHECK(d.jobs_completed == 0U);
    CHECK(d.results_published == 0U);
    CHECK(d.last_cancelled == 1U);

    /* A different job_seq is not cancelled by a stale token. */
    reset_fake_runtime();
    job.job_seq = 32U;
    CHECK(sampling_request(&job) == SAMPLING_OK);
    CHECK(sampling_service_step(0U) == 1);
    CHECK(sampling_poll_result(&res) == 1);
    CHECK(res.job_seq == 32U);
}

static void test_queue_capacity_and_drop(void)
{
    sampling_job_t job;
    sampling_result_t res;
    sampling_diagnostics_t d;
    uint32_t i;

    reset_fake_runtime();
    for (i = 0U; i < SAMPLING_JOB_QUEUE_COUNT; i++) {
        job = make_job(4U, 40U + i, (uint8_t)i);
        CHECK(sampling_request(&job) == SAMPLING_OK);
    }
    CHECK(stub_os_queue_item_count(route_car_sample_job_queue()) == 4U);
    job = make_job(4U, 44U, 4U);
    CHECK(sampling_request(&job) == SAMPLING_ERR_QUEUE_FULL);
    CHECK(stub_os_queue_item_count(route_car_sample_job_queue()) == 4U);
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.jobs_requested == 5U);
    CHECK(d.jobs_accepted == 4U);
    CHECK(d.jobs_rejected == 1U);

    for (i = 0U; i < SAMPLING_RESULT_QUEUE_COUNT; i++) {
        CHECK(sampling_service_step(0U) == 1);
        CHECK(sampling_poll_result(&res) == 1);
        CHECK(res.job_seq == 40U + i);
        CHECK(res.point_index == (uint8_t)i);
    }

    /* Result queue full: completed result is dropped and counted. */
    reset_fake_runtime();
    for (i = 0U; i < SAMPLING_RESULT_QUEUE_COUNT; i++) {
        job = make_job(5U, 50U + i, (uint8_t)i);
        CHECK(sampling_request(&job) == SAMPLING_OK);
        CHECK(sampling_service_step(0U) == 1);
    }
    CHECK(stub_os_queue_item_count(route_car_sample_result_queue()) == 4U);
    job = make_job(5U, 54U, 4U);
    CHECK(sampling_request(&job) == SAMPLING_OK);
    CHECK(sampling_service_step(0U) == 1);
    CHECK(stub_os_queue_item_count(route_car_sample_result_queue()) == 4U);
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.jobs_completed == 5U);
    CHECK(d.results_published == 4U);
    CHECK(d.results_dropped == 1U);
    CHECK(d.last_result_valid == 0U);
    for (i = 0U; i < SAMPLING_RESULT_QUEUE_COUNT; i++) {
        CHECK(sampling_poll_result(&res) == 1);
        CHECK(res.job_seq == 50U + i);
    }
    CHECK(sampling_poll_result(&res) == 0);
}

static void test_invalid_and_thread_hook(void)
{
    sampling_job_t job = make_job(6U, 61U, 5U);
    sampling_result_t res;
    sampling_diagnostics_t d;
    jmp_buf env;
    int jumped;

    reset_fake_runtime();
    CHECK(sampling_request(NULL) == SAMPLING_ERR_ARGUMENT);
    CHECK(sampling_poll_result(NULL) == SAMPLING_ERR_ARGUMENT);
    CHECK(sampling_service_step(0U) == 0);

    CHECK(sampling_request(&job) == SAMPLING_OK);
    stub_os_arm_queue_get_jump(&env, 2U);
    jumped = setjmp(env);
    if (jumped == 0) {
        route_car_sampling_thread_body();
        CHECK(!"thread body returned");
    }
    CHECK(jumped == 1);
    CHECK(g_mq2_calls == 1U);
    CHECK(g_pm25_calls == 1U);
    CHECK(sampling_poll_result(&res) == 1);
    CHECK(res.run_id == 6U);
    CHECK(res.job_seq == 61U);
    CHECK(res.point_index == 5U);
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.jobs_completed == 1U);
    CHECK(d.results_published == 1U);
}

static void test_diagnostics_cache_no_hardware(void)
{
    sampling_diagnostics_t d;

    reset_fake_runtime();
    g_adc_stats.reads = 9U;
    g_adc_stats.lock_timeouts = 3U;
    g_adc_stats.conversion_timeouts = 4U;
    g_adc_stats.init_failures = 0U;
    g_adc_ready = true;
    g_pm25_ready = true;
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.initialized == 1U);
    CHECK(d.adc_ready == 1U);
    CHECK(d.pm25_ready == 1U);
    CHECK(d.adc_reads == 9U);
    CHECK(d.adc_lock_timeouts == 3U);
    CHECK(d.adc_conversion_timeouts == 4U);
    CHECK(g_mq2_calls == 0U);
    CHECK(g_pm25_calls == 0U);
    CHECK(g_force_high_calls >= 0);
    CHECK(sampling_get_diagnostics(NULL) == -1);

    g_adc_ready = false;
    g_pm25_ready = false;
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.adc_ready == 0U);
    CHECK(d.pm25_ready == 0U);
}

int main(void)
{
    sampling_job_t job = make_job(0U, 1U, 0U);
    sampling_result_t res;
    sampling_diagnostics_t d;
    uint32_t alloc0;

    stub_reset();

    /* API guards before initialization. */
    CHECK(!sampling_is_initialized());
    CHECK(sampling_request(&job) == SAMPLING_ERR_NOT_INITIALIZED);
    CHECK(sampling_poll_result(&res) == SAMPLING_ERR_NOT_INITIALIZED);
    CHECK(sampling_service_step(0U) == SAMPLING_ERR_NOT_INITIALIZED);

    /* Struct sizes match the 4 x 48 byte fixed queue resource table. */
    CHECK(sizeof(sampling_job_t) == 48U);
    CHECK(sizeof(sampling_result_t) == 48U);
    CHECK(osMessageQueueGetCapacity(route_car_sample_job_queue()) == 4U);
    CHECK(osMessageQueueGetMsgSize(route_car_sample_job_queue()) == 48U);
    CHECK(osMessageQueueGetCapacity(route_car_sample_result_queue()) == 4U);
    CHECK(osMessageQueueGetMsgSize(route_car_sample_result_queue()) == 48U);

    alloc0 = stub_os_alloc_calls();
    CHECK(route_car_sampling_init() == 0);
    CHECK(route_car_sampling_init() == 0);
    CHECK(stub_os_alloc_calls() == alloc0);
    CHECK(sampling_is_initialized());
    CHECK(!sampling_is_busy());
    CHECK(g_pm25_init_calls == 1);
    CHECK(g_adc_init_calls == 1);
    CHECK(sampling_get_diagnostics(&d) == 0);
    CHECK(d.initialized == 1U);
    CHECK(d.adc_ready == 1U);
    CHECK(d.pm25_ready == 1U);
    CHECK(d.jobs_requested == 0U);
    CHECK(!sampling_is_busy());

    test_happy_path();
    test_quality_and_fault_mapping();
    test_budget_expiry();
    test_cancellation();
    test_queue_capacity_and_drop();
    test_invalid_and_thread_hook();
    test_diagnostics_cache_no_hardware();

    CHECK(stub_os_alloc_calls() == alloc0);
    CHECK(stub_os_queue_item_count(route_car_sample_job_queue()) == 0U);
    CHECK(stub_os_queue_item_count(route_car_sample_result_queue()) == 0U);
    CHECK(stub_lock_max_depth() <= 1U);

    printf("test_sampling_service: PASS\n");
    return 0;
}
