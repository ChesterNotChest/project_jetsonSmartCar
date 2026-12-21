/*
 * Real firmware-adapter test for calibration_diag_execute() persistence
 * actions.  Links real calibration_diag.c, calibration.c,
 * platform/calibration_persist.c, platform/flash_store.c,
 * serial/protocol_port.c and mission/mission_hal.c; only pins/peripherals/OS
 * and motion outputs are stubbed so that the production weak-dispatch chain
 * (route_port_calibration_dispatch / mission_hal_persist_execute) is
 * exercised under the shared calibration mutex with an in-memory Flash image.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"
#include "mission/mission_hal.h"
#include "motion/calibration.h"
#include "motion/calibration_diag.h"
#include "motion/motion_control.h"
#include "platform/calibration_persist.h"
#include "platform/flash_store.h"
#include "platform/route_car_resources.h"
#include "sampling/sampling.h"
#include "serial/protocol_port.h"
#include "serial/uart1_port.h"

static uint8_t s_flash[2U * FLASH_STORE_PAGE_BYTES];
static motion_wheel_state_t s_wheels[MOTION_WHEEL_COUNT];

static int s_fake_mutex_object;
static int s_mutex_depth;
static int s_mutex_acquire_calls;
static int s_mutex_release_calls;
static bool s_mutex_fail;

/* ---- Flash backend ------------------------------------------------------ */
static int mem_read(uint32_t offset, void *data, size_t size)
{
    assert(data != NULL);
    assert(offset <= sizeof(s_flash) && size <= sizeof(s_flash) - offset);
    memcpy(data, s_flash + offset, size);
    return 0;
}

static int mem_erase(uint32_t page)
{
    assert(page < 2U);
    memset(s_flash + page * FLASH_STORE_PAGE_BYTES, 0xFF,
           FLASH_STORE_PAGE_BYTES);
    return 0;
}

static int mem_program(uint32_t offset, uint32_t word)
{
    assert(offset <= sizeof(s_flash) && 4U <= sizeof(s_flash) - offset);
    memcpy(s_flash + offset, &word, sizeof(word));
    return 0;
}

void flash_store_at32_init(void)
{
    flash_store_backend_t backend;
    backend.read = mem_read;
    backend.erase = mem_erase;
    backend.program = mem_program;
    flash_store_init(&backend);
}

/* ---- OS / resource stubs ------------------------------------------------ */
uint32_t LOS_IntLock(void)
{
    return 0U;
}

void LOS_IntRestore(uint32_t state)
{
    (void)state;
}

uint32_t osKernelGetTickCount(void)
{
    return 1000U;
}

uint32_t osKernelGetTickFreq(void)
{
    return 1000U;
}

osStatus_t osDelay(uint32_t ticks)
{
    (void)ticks;
    return osOK;
}

osMessageQueueId_t osMessageQueueNew(uint32_t msg_count, uint32_t msg_size,
                                     const void *attr)
{
    (void)msg_count;
    (void)msg_size;
    (void)attr;
    return NULL;
}

osStatus_t osMessageQueuePut(osMessageQueueId_t mq_id, const void *msg_ptr,
                             uint8_t msg_prio, uint32_t timeout)
{
    (void)mq_id;
    (void)msg_ptr;
    (void)msg_prio;
    (void)timeout;
    return osErrorResource;
}

osStatus_t osMessageQueueGet(osMessageQueueId_t mq_id, void *msg_ptr,
                             uint8_t *msg_prio, uint32_t timeout)
{
    (void)mq_id;
    (void)msg_ptr;
    (void)msg_prio;
    (void)timeout;
    return osErrorResource;
}

osMutexId_t osMutexNew(const void *attr)
{
    (void)attr;
    return NULL;
}

osMutexId_t route_car_calibration_mutex(void)
{
    return &s_fake_mutex_object;
}

int route_car_calibration_mutex_is_held(void);

int route_car_calibration_mutex_is_held(void)
{
    return s_mutex_depth;
}

osStatus_t osMutexAcquire(osMutexId_t mutex_id, uint32_t timeout)
{
    (void)timeout;
    if (mutex_id != &s_fake_mutex_object) {
        return osErrorParameter;
    }
    s_mutex_acquire_calls++;
    if (s_mutex_fail) {
        return osErrorTimeout;
    }
    s_mutex_depth++;
    return osOK;
}

osStatus_t osMutexRelease(osMutexId_t mutex_id)
{
    if (mutex_id != &s_fake_mutex_object) {
        return osErrorParameter;
    }
    s_mutex_release_calls++;
    assert(s_mutex_depth > 0);
    s_mutex_depth--;
    return osOK;
}

osMessageQueueId_t route_car_tx_control_queue(void)
{
    return NULL;
}

osMessageQueueId_t route_car_tx_telemetry_queue(void)
{
    return NULL;
}

osMessageQueueId_t route_car_serial_cmd_queue(void)
{
    return NULL;
}

bool uart1_read(uint8_t *byte)
{
    if (byte != NULL) {
        *byte = 0U;
    }
    return false;
}

uint32_t uart1_write(const uint8_t *data, uint32_t len)
{
    (void)data;
    return len;
}

uint32_t uart1_tx_completed(void)
{
    return 0U;
}

uint32_t uart1_tx_dropped(void)
{
    return 0U;
}

uint32_t uart1_rx_overflow(void)
{
    return 0U;
}

/* ---- Motion / sampling stubs used by mission_hal.c --------------------- */
void motion_cmd_straight(int32_t speed_mm_s, int32_t target_heading_mdeg)
{
    (void)speed_mm_s;
    (void)target_heading_mdeg;
}

void motion_cmd_turn(int32_t turn_rate_mdeg_s)
{
    (void)turn_rate_mdeg_s;
}

void motion_cmd_stop(void)
{
}

void motion_get_pose(int32_t *x_mm, int32_t *y_mm, int32_t *heading_mdeg)
{
    if (x_mm != NULL) {
        *x_mm = 0;
    }
    if (y_mm != NULL) {
        *y_mm = 0;
    }
    if (heading_mdeg != NULL) {
        *heading_mdeg = 90000;
    }
}

void motion_reset_pose(int32_t x_mm, int32_t y_mm, int32_t heading_mdeg)
{
    (void)x_mm;
    (void)y_mm;
    (void)heading_mdeg;
}

void motion_reset_dt_stats(void)
{
}

void motion_get_wheel_state(motion_wheel_state_t out[MOTION_WHEEL_COUNT])
{
    memcpy(out, s_wheels, sizeof(s_wheels));
}

void motion_get_calibration_summary(motion_calibration_summary_t *out)
{
    memset(out, 0, sizeof(*out));
}

void motion_get_dt_stats(motion_dt_stats_t *out)
{
    memset(out, 0, sizeof(*out));
}

bool motion_calibration_test_active(void)
{
    return calibration_test_is_active();
}

void sampling_cancel(uint32_t run_id, uint32_t job_seq)
{
    (void)run_id;
    (void)job_seq;
}

int sampling_request(const sampling_job_t *job)
{
    (void)job;
    return SAMPLING_OK;
}

int sampling_poll_result(sampling_result_t *out)
{
    (void)out;
    return 0;
}

/* ---- Test helpers ------------------------------------------------------- */
static void reset_mutex_counters(void)
{
    s_mutex_depth = 0;
    s_mutex_acquire_calls = 0;
    s_mutex_release_calls = 0;
    s_mutex_fail = false;
}

static void expect_locked_call(const char *action, const char *const *args,
                               uint32_t arg_count, int expected_rc,
                               const char *expected)
{
    char response[384];
    int acquire_before = s_mutex_acquire_calls;
    int release_before = s_mutex_release_calls;
    int rc = calibration_diag_execute(action, args, arg_count, response,
                                      sizeof(response));

    assert(rc == expected_rc);
    assert(strcmp(response, expected) == 0);
    assert(s_mutex_acquire_calls == acquire_before + 1);
    assert(s_mutex_release_calls == release_before + 1);
    assert(s_mutex_depth == 0);
}

static void expect_unlocked_frame(const char *action,
                                  const char *const *args,
                                  uint32_t arg_count, const char *expected)
{
    char response[384];
    int acquire_before = s_mutex_acquire_calls;
    int release_before = s_mutex_release_calls;
    int rc = calibration_diag_execute(action, args, arg_count, response,
                                      sizeof(response));

    assert(rc < 0);
    assert(strcmp(response, expected) == 0);
    assert(s_mutex_acquire_calls == acquire_before);
    assert(s_mutex_release_calls == release_before);
    assert(s_mutex_depth == 0);
}

static void expect_cmd(const char *action, const char *const *args,
                       uint32_t arg_count, const char *expected)
{
    expect_locked_call(action, args, arg_count, 0, expected);
}

static void expect_lock_failure_busy(const char *action,
                                     const char *const *args,
                                     uint32_t arg_count)
{
    char response[384];
    int acquire_before = s_mutex_acquire_calls;
    int release_before = s_mutex_release_calls;
    int rc = calibration_diag_execute(action, args, arg_count, response,
                                      sizeof(response));

    assert(rc < 0);
    assert(strcmp(response, "ERR|CALIBRATE|BUSY") == 0);
    assert(s_mutex_acquire_calls == acquire_before + 1);
    assert(s_mutex_release_calls == release_before);
    assert(s_mutex_depth == 0);
}

int main(void)
{
    const char *signs[8] = {"1", "1", "1", "1", "1", "1", "1", "1"};
    const char *map[4] = {"1", "2", "3", "4"};
    const char *turn[3] = {"1000", "200", "1000"};
    const char *limits[2] = {"200", "4000"};
    const char *extra[1] = {"extra"};
    const char *wheel_args[4][5] = {
        {"0", "5000", "200", "0", "0"},
        {"1", "5000", "200", "0", "0"},
        {"2", "5000", "200", "0", "0"},
        {"3", "5000", "200", "0", "0"},
    };
    const char *wheel_resp[4] = {
        "OK|CALIBRATE|SET_WHEEL|0|5000|200|0|0|0",
        "OK|CALIBRATE|SET_WHEEL|1|5000|200|0|0|0",
        "OK|CALIBRATE|SET_WHEEL|2|5000|200|0|0|0",
        "OK|CALIBRATE|SET_WHEEL|3|5000|200|0|0|0",
    };
    size_t i;

    memset(s_flash, 0xFF, sizeof(s_flash));
    memset(s_wheels, 0, sizeof(s_wheels));
    reset_mutex_counters();
    calibration_init();
    assert(route_car_calibration_restore() == 0);

    /* Boot with empty Flash: GET/DIAG/LOAD take the shared mutex and the
     * platform error code is preserved. */
    expect_locked_call("GET", (const char *const[]){"STATUS"}, 1U, 0,
                       "OK|CALIBRATE|GET|STATUS|0|0|0|0|NONE");
    expect_locked_call("LOAD", NULL, 0U, -1,
                       "ERR|CALIBRATE|PERSIST_EMPTY");
    expect_locked_call(
        "DIAG", NULL, 0U, 0,
        "OK|CALIBRATE|DIAG|1|0|0|-1|00000000|0|0|0|0|0|0|NONE");

    /* Standard actions through route_port_calibration_dispatch. */
    expect_cmd("RESET", NULL, 0U, "OK|CALIBRATE|RESET|0");
    expect_cmd("SET_VERSION", (const char *const[]){"1"}, 1U,
               "OK|CALIBRATE|SET_VERSION|1|0");
    expect_cmd("SET_MAP", map, 4U, "OK|CALIBRATE|SET_MAP|1|2|3|4|0");
    expect_cmd("SET_SIGNS", signs, 8U,
               "OK|CALIBRATE|SET_SIGNS|1|1|1|1|1|1|1|1|0");
    for (i = 0U; i < 4U; i++) {
        expect_locked_call("SET_WHEEL", wheel_args[i], 5U, 0,
                           wheel_resp[i]);
    }
    expect_cmd("SET_TURN", turn, 3U,
               "OK|CALIBRATE|SET_TURN|1000|200|1000|0");
    expect_cmd("SET_LIMITS", limits, 2U,
               "OK|CALIBRATE|SET_LIMITS|200|4000|0");
    expect_cmd("CHECK", NULL, 0U, "OK|CALIBRATE|CHECK|1|1|0");

    /* SAVE/LOAD/DEFAULTS through mission_hal_persist_execute and real Flash. */
    expect_locked_call("SAVE", NULL, 0U, 0, "OK|CALIBRATE|SAVE|1|1");
    expect_locked_call("SAVE", NULL, 0U, 0, "OK|CALIBRATE|SAVE|1|1");
    expect_locked_call(
        "DIAG", NULL, 0U, 0,
        "OK|CALIBRATE|DIAG|1|126|1|0|FD4BAF1C|1|0|1|1|1|0|NONE");
    expect_locked_call("DEFAULTS", NULL, 0U, 0,
                       "OK|CALIBRATE|DEFAULTS|0");
    expect_locked_call("GET", (const char *const[]){"STATUS"}, 1U, 0,
                       "OK|CALIBRATE|GET|STATUS|0|0|0|0|NONE");
    expect_locked_call("SAVE", NULL, 0U, -1,
                       "ERR|CALIBRATE|NOT_CALIBRATED");
    expect_locked_call("LOAD", NULL, 0U, 0, "OK|CALIBRATE|LOAD|1|1");
    expect_locked_call("GET", (const char *const[]){"STATUS"}, 1U, 0,
                       "OK|CALIBRATE|GET|STATUS|1|1|1|0|NONE");

    /* Parking precondition: nonzero wheel output rejects SAVE as BUSY. */
    s_wheels[0].pwm_out = 200;
    expect_locked_call("SAVE", NULL, 0U, -1, "ERR|CALIBRATE|BUSY");
    s_wheels[0].pwm_out = 0;

    /* Active calibration test rejects SAVE as BUSY, then completes. */
    {
        calibration_motion_request_t req;
        memset(&req, 0, sizeof(req));
        req.action = CAL_ACTION_RAW;
        req.wheel = 0;
        req.duration_ms = 100U;
        calibration_set_test_running(&req);
        expect_locked_call("SAVE", NULL, 0U, -1, "ERR|CALIBRATE|BUSY");
        calibration_complete_test();
        /* Test record changed from IDLE to COMPLETED, so content is new. */
        expect_locked_call("SAVE", NULL, 0U, 0, "OK|CALIBRATE|SAVE|2|1");
    }

    /* Extra arguments are rejected before any mutex/backend work. */
    expect_unlocked_frame("SAVE", extra, 1U, "ERR|CALIBRATE|BAD_FRAME");
    expect_unlocked_frame("LOAD", extra, 1U, "ERR|CALIBRATE|BAD_FRAME");
    expect_unlocked_frame("DEFAULTS", extra, 1U, "ERR|CALIBRATE|BAD_FRAME");
    expect_unlocked_frame("DIAG", extra, 1U, "ERR|CALIBRATE|BAD_FRAME");

    /* Mutex acquisition failure maps to BUSY without calling the backend. */
    s_mutex_fail = true;
    expect_lock_failure_busy("GET",
                             (const char *const[]){"STATUS"}, 1U);
    expect_lock_failure_busy("DIAG", NULL, 0U);
    expect_lock_failure_busy("SAVE", NULL, 0U);
    expect_lock_failure_busy("LOAD", NULL, 0U);
    s_mutex_fail = false;

    /* Corrupted Flash preserves current RAM calibration and reports PERSIST_IO. */
    s_flash[24] ^= 1U;
    s_flash[FLASH_STORE_PAGE_BYTES + 24U] ^= 1U;
    expect_locked_call("LOAD", NULL, 0U, -1,
                       "ERR|CALIBRATE|PERSIST_IO");
    expect_locked_call("GET", (const char *const[]){"STATUS"}, 1U, 0,
                       "OK|CALIBRATE|GET|STATUS|1|1|1|0|NONE");
    assert(route_car_calibration_mutex_is_held() == 0);

    puts("test_calibration_diag_persist PASS");
    return 0;
}
