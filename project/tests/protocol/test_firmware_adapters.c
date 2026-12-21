/*
 * Real firmware adapter test: compile serial/protocol_port.c and
 * mission/mission_hal.c without ROUTE_CAR_HOST_TEST and verify the real
 * firmware branches: calibration command/Persist dispatch acquires and
 * releases route_car_calibration_mutex, DIAG enforces zero arguments,
 * direct SAVE/LOAD/DEFAULTS bypass is rejected, and persistence executed by
 * the motion thread is serialized with the same mutex.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"
#include "mission/mission_hal.h"
#include "mission/polyline_mission.h"
#include "motion/calibration.h"
#include "motion/motion_control.h"
#include "platform/calibration_persist.h"
#include "platform/route_car_resources.h"
#include "sampling/sampling.h"
#include "serial/protocol_port.h"
#include "serial/uart1_port.h"

static int s_mutex_held;
static int s_mutex_depth;
static int s_mutex_acquire_calls;
static int s_mutex_release_calls;
static bool s_mutex_fail;
static int s_fake_mutex_object;

/* Fake 16-entry serial_cmd_q with programmable consumer interleaving. */
#define FAKE_CMD_CAP 16U
enum {
    PUT_HOOK_NONE = 0,
    PUT_HOOK_FAIL,
    PUT_HOOK_CONSUME_AFTER_ENQUEUE,
    PUT_HOOK_CONSUME_BEFORE_ENQUEUE,
};
static mission_cmd_t s_fake_cmd_q[FAKE_CMD_CAP];
static uint32_t s_fake_cmd_head;
static uint32_t s_fake_cmd_tail;
static uint32_t s_fake_cmd_count;
static int s_fake_cmd_obj;
static int s_put_hook;
static bool s_put_hook_consumed;

static int s_cal_command_calls;
static int s_cal_persist_calls;
static uint32_t s_sampling_cancel_calls;
static uint32_t s_sampling_cancel_run;
static uint32_t s_sampling_cancel_seq;
static bool s_cal_command_saw_lock;
static bool s_cal_persist_saw_lock;
static char s_last_action[32];

uint32_t LOS_IntLock(void) { return 0U; }
void LOS_IntRestore(uint32_t state) { (void)state; }

osKernelState_t osKernelGetState(void) { return osKernelRunning; }
uint32_t osKernelGetTickCount(void) { return 1000U; }
uint32_t osKernelGetTickFreq(void) { return 1000U; }
osStatus_t osDelay(uint32_t ticks) { (void)ticks; return osOK; }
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
    mission_cmd_t tmp;
    (void)msg_prio;
    (void)timeout;
    if (mq_id != (osMessageQueueId_t)&s_fake_cmd_obj || msg_ptr == NULL) {
        return osErrorParameter;
    }
    if (s_put_hook == PUT_HOOK_FAIL) {
        return osErrorResource;
    }
    if (s_put_hook == PUT_HOOK_CONSUME_BEFORE_ENQUEUE) {
        s_put_hook_consumed = mission_hal_command_poll(&tmp);
    }
    if (s_fake_cmd_count >= FAKE_CMD_CAP) {
        return osErrorResource;
    }
    s_fake_cmd_q[s_fake_cmd_tail] = *(const mission_cmd_t *)msg_ptr;
    s_fake_cmd_tail = (s_fake_cmd_tail + 1U) % FAKE_CMD_CAP;
    s_fake_cmd_count++;
    if (s_put_hook == PUT_HOOK_CONSUME_AFTER_ENQUEUE) {
        s_put_hook_consumed = mission_hal_command_poll(&tmp);
    }
    return osOK;
}
osStatus_t osMessageQueueGet(osMessageQueueId_t mq_id, void *msg_ptr,
                             uint8_t *msg_prio, uint32_t timeout)
{
    (void)msg_prio;
    (void)timeout;
    if (mq_id != (osMessageQueueId_t)&s_fake_cmd_obj || msg_ptr == NULL) {
        return osErrorParameter;
    }
    if (s_fake_cmd_count == 0U) {
        return osErrorResource;
    }
    *(mission_cmd_t *)msg_ptr = s_fake_cmd_q[s_fake_cmd_head];
    s_fake_cmd_head = (s_fake_cmd_head + 1U) % FAKE_CMD_CAP;
    s_fake_cmd_count--;
    return osOK;
}
osMutexId_t osMutexNew(const void *attr) { (void)attr; return NULL; }
osMutexId_t route_car_calibration_mutex(void) { return &s_fake_mutex_object; }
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
    s_mutex_held = 1;
    s_mutex_depth++;
    return osOK;
}
osStatus_t osMutexRelease(osMutexId_t mutex_id)
{
    if (mutex_id != &s_fake_mutex_object) {
        return osErrorParameter;
    }
    s_mutex_release_calls++;
    s_mutex_held = 0;
    if (s_mutex_depth > 0) {
        s_mutex_depth--;
    }
    return osOK;
}

osMessageQueueId_t route_car_tx_control_queue(void) { return NULL; }
osMessageQueueId_t route_car_tx_telemetry_queue(void) { return NULL; }
osMessageQueueId_t route_car_serial_cmd_queue(void)
{
    return (osMessageQueueId_t)&s_fake_cmd_obj;
}

bool uart1_read(uint8_t *byte) { (void)byte; return false; }
uint32_t uart1_write(const uint8_t *data, uint32_t len)
{
    (void)data;
    return len;
}
uint32_t uart1_tx_completed(void) { return 0U; }
uint32_t uart1_tx_dropped(void) { return 0U; }
uint32_t uart1_rx_overflow(void) { return 0U; }

int calibration_command(const char *action_name,
                        const char *const *args, uint32_t arg_count,
                        calibration_result_t *result)
{
    (void)args;
    (void)arg_count;
    s_cal_command_calls++;
    s_cal_command_saw_lock = (s_mutex_held != 0 && s_mutex_depth == 1);
    (void)snprintf(s_last_action, sizeof(s_last_action), "%s", action_name);
    memset(result, 0, sizeof(*result));
    result->ok = true;
    (void)snprintf(result->action_name, sizeof(result->action_name), "%s",
                   action_name);
    (void)snprintf(result->payload, sizeof(result->payload), "STATUS|7|1|1|0|NONE");
    return 0;
}

int calibration_persist_command(const char *action, calibration_result_t *result)
{
    s_cal_persist_calls++;
    s_cal_persist_saw_lock = (s_mutex_held != 0 && s_mutex_depth == 1);
    (void)snprintf(s_last_action, sizeof(s_last_action), "%s", action);
    memset(result, 0, sizeof(*result));
    result->ok = true;
    (void)snprintf(result->action_name, sizeof(result->action_name), "%s",
                   action);
    if (strcmp(action, "DIAG") == 0) {
        (void)snprintf(result->payload, sizeof(result->payload),
                       "1|0|0|-1|00000000|0|0|7|1|1|0|NONE");
    } else if (strcmp(action, "SAVE") == 0 ||
               strcmp(action, "LOAD") == 0) {
        (void)snprintf(result->payload, sizeof(result->payload), "3|1");
    } else {
        (void)snprintf(result->payload, sizeof(result->payload), "0");
    }
    return 0;
}

void motion_cmd_straight(int32_t speed_mm_s, int32_t target_heading_mdeg)
{
    (void)speed_mm_s;
    (void)target_heading_mdeg;
}
void motion_cmd_turn(int32_t turn_rate_mdeg_s) { (void)turn_rate_mdeg_s; }
void motion_cmd_stop(void) {}
void motion_get_pose(int32_t *x_mm, int32_t *y_mm, int32_t *heading_mdeg)
{
    if (x_mm) *x_mm = 0;
    if (y_mm) *y_mm = 0;
    if (heading_mdeg) *heading_mdeg = 90000;
}
void motion_reset_pose(int32_t x_mm, int32_t y_mm, int32_t heading_mdeg)
{
    (void)x_mm;
    (void)y_mm;
    (void)heading_mdeg;
}
void motion_reset_dt_stats(void) {}
void motion_get_wheel_state(motion_wheel_state_t out[MOTION_WHEEL_COUNT])
{
    memset(out, 0, sizeof(motion_wheel_state_t) * MOTION_WHEEL_COUNT);
}
void motion_get_calibration_summary(motion_calibration_summary_t *out)
{
    memset(out, 0, sizeof(*out));
    out->calibrated = true;
    out->calibration_version = 7U;
    out->settle_speed_threshold_mm_s = 10;
    out->max_speed_mm_s = 200;
    out->fault = 0U;
}
void motion_get_dt_stats(motion_dt_stats_t *out)
{
    memset(out, 0, sizeof(*out));
    out->max_control_interval_us = 8000U;
}
bool motion_calibration_test_active(void) { return false; }
int sampling_request(const sampling_job_t *job) { (void)job; return SAMPLING_OK; }
int sampling_poll_result(sampling_result_t *out) { (void)out; return 0; }
void sampling_cancel(uint32_t run_id, uint32_t job_seq)
{
    s_sampling_cancel_calls++;
    s_sampling_cancel_run = run_id;
    s_sampling_cancel_seq = job_seq;
}

static void reset_fake(void)
{
    mission_cmd_t tmp;
    s_fake_cmd_head = 0U;
    s_fake_cmd_tail = 0U;
    s_fake_cmd_count = 0U;
    s_put_hook = PUT_HOOK_NONE;
    s_put_hook_consumed = false;
    while (mission_hal_command_poll(&tmp)) {
        /* drain any prior reservation */
    }
    s_mutex_held = 0;
    s_mutex_depth = 0;
    s_mutex_acquire_calls = 0;
    s_mutex_release_calls = 0;
    s_mutex_fail = false;
    s_cal_command_calls = 0;
    s_cal_persist_calls = 0;
    s_cal_command_saw_lock = false;
    s_cal_persist_saw_lock = false;
    s_last_action[0] = '\0';
    s_sampling_cancel_calls = 0U;
    s_sampling_cancel_run = 0U;
    s_sampling_cancel_seq = 0U;
}

static void test_protocol_port_calibration_lock_and_args(void)
{
    route_port_calibration_result_t out;
    const char *args[2];
    int rc;

    reset_fake();
    args[0] = "STATUS";
    args[1] = NULL;
    rc = route_port_calibration_dispatch("GET", args, 1U, &out);
    assert(rc == 0 && out.ok);
    assert(s_cal_command_calls == 1 && s_cal_persist_calls == 0);
    assert(s_cal_command_saw_lock);
    assert(s_mutex_acquire_calls == 1 && s_mutex_release_calls == 1);
    assert(s_mutex_depth == 0 && !s_mutex_held);
    assert(strcmp(s_last_action, "GET") == 0);
    assert(strstr(out.payload, "STATUS|7|") != NULL);

    /* DIAG takes zero arguments and goes through persist under the mutex. */
    reset_fake();
    rc = route_port_calibration_dispatch("DIAG", NULL, 0U, &out);
    assert(rc == 0 && out.ok);
    assert(s_cal_persist_calls == 1 && s_cal_command_calls == 0);
    assert(s_cal_persist_saw_lock);
    assert(s_mutex_acquire_calls == 1 && s_mutex_release_calls == 1);
    assert(s_mutex_depth == 0);
    assert(strcmp(s_last_action, "DIAG") == 0);

    /* Extra DIAG argument is rejected before any lock/command call. */
    reset_fake();
    args[0] = "extra";
    rc = route_port_calibration_dispatch("DIAG", args, 1U, &out);
    assert(rc != 0 && !out.ok);
    assert(strcmp(out.error_code, "BAD_FRAME") == 0);
    assert(s_cal_persist_calls == 0 && s_mutex_acquire_calls == 0);
    assert(s_mutex_depth == 0);

    /* Direct write-persistence bypass is rejected (must run on motion thread). */
    reset_fake();
    rc = route_port_calibration_dispatch("SAVE", NULL, 0U, &out);
    assert(rc != 0 && !out.ok);
    assert(strcmp(out.error_code, "BAD_ACTION") == 0);
    assert(s_cal_persist_calls == 0 && s_mutex_acquire_calls == 0);
    rc = route_port_calibration_dispatch("LOAD", NULL, 0U, &out);
    assert(rc != 0 && strcmp(out.error_code, "BAD_ACTION") == 0);
    rc = route_port_calibration_dispatch("DEFAULTS", NULL, 0U, &out);
    assert(rc != 0 && strcmp(out.error_code, "BAD_ACTION") == 0);
    assert(s_cal_persist_calls == 0);

    /* Failed mutex acquisition reports BUSY without calling the command core. */
    reset_fake();
    s_mutex_fail = true;
    rc = route_port_calibration_dispatch("GET", args, 0U, &out);
    assert(rc != 0 && !out.ok);
    assert(strcmp(out.error_code, "BUSY") == 0);
    assert(s_cal_command_calls == 0 && s_mutex_depth == 0);
}

static void test_mission_hal_persist_lock(void)
{
    mission_persist_result_t res;
    bool ok;

    reset_fake();
    ok = mission_hal_persist_execute(MISSION_PERSIST_ACTION_SAVE, &res);
    assert(ok && res.ok);
    assert(s_cal_persist_calls == 1);
    assert(s_cal_persist_saw_lock);
    assert(s_mutex_acquire_calls == 1 && s_mutex_release_calls == 1);
    assert(s_mutex_depth == 0 && !s_mutex_held);
    assert(strcmp(s_last_action, "SAVE") == 0);
    assert(strcmp(res.action_name, "SAVE") == 0);
    assert(strcmp(res.payload, "3|1") == 0);

    reset_fake();
    ok = mission_hal_persist_execute(MISSION_PERSIST_ACTION_LOAD, &res);
    assert(ok && strcmp(res.action_name, "LOAD") == 0);
    assert(s_cal_persist_saw_lock && s_mutex_depth == 0);

    reset_fake();
    ok = mission_hal_persist_execute(MISSION_PERSIST_ACTION_DEFAULTS, &res);
    assert(ok && strcmp(res.action_name, "DEFAULTS") == 0);
    assert(strcmp(res.payload, "0") == 0);
    assert(s_cal_persist_saw_lock && s_mutex_depth == 0);

    reset_fake();
    s_mutex_fail = true;
    ok = mission_hal_persist_execute(MISSION_PERSIST_ACTION_SAVE, &res);
    assert(!ok && !res.ok);
    assert(strcmp(res.error_code, "BUSY") == 0);
    assert(s_cal_persist_calls == 0);
    assert(s_mutex_depth == 0);

    reset_fake();
    ok = mission_hal_persist_execute(99U, &res);
    assert(!ok && s_cal_persist_calls == 0 && s_mutex_acquire_calls == 0);

    /* Sampling cancel wrapper forwards run/job tuple to sampling_cancel. */
    reset_fake();
    mission_hal_sample_cancel(7U, 9U);
    assert(s_sampling_cancel_calls == 1U);
    assert(s_sampling_cancel_run == 7U && s_sampling_cancel_seq == 9U);
}

static void test_mission_hal_command_post_interleaving_and_rollback(void)
{
    mission_cmd_t cmd;
    mission_cmd_t out;
    uint32_t i;

    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = (uint8_t)MISSION_CMD_ROUTE_COMMITTED;
    reset_fake();

    /* Put failure must roll back the reservation: full 16-entry capacity is
     * still available afterwards. */
    s_put_hook = PUT_HOOK_FAIL;
    assert(!mission_hal_command_post(&cmd));
    s_put_hook = PUT_HOOK_NONE;
    for (i = 0U; i < FAKE_CMD_CAP; ++i) {
        assert(mission_hal_command_post(&cmd));
    }
    assert(!mission_hal_command_post(&cmd));
    assert(s_fake_cmd_count == FAKE_CMD_CAP);
    for (i = 0U; i < FAKE_CMD_CAP; ++i) {
        assert(mission_hal_command_poll(&out));
    }
    assert(!mission_hal_command_poll(&out));
    assert(mission_hal_command_space() != 0U);

    /* Consumer preempts inside Put after enqueue, 16 times: reservation was
     * already counted, so the consumer decrements it back to zero and no
     * phantom outstanding slot remains. */
    s_put_hook = PUT_HOOK_CONSUME_AFTER_ENQUEUE;
    for (i = 0U; i < FAKE_CMD_CAP; ++i) {
        s_put_hook_consumed = false;
        assert(mission_hal_command_post(&cmd));
        assert(s_put_hook_consumed);
        assert(s_fake_cmd_count == 0U);
    }
    s_put_hook = PUT_HOOK_NONE;
    /* If a phantom count leaked, one of these 16 posts would fail. */
    for (i = 0U; i < FAKE_CMD_CAP; ++i) {
        assert(mission_hal_command_post(&cmd));
    }
    assert(!mission_hal_command_post(&cmd));
    for (i = 0U; i < FAKE_CMD_CAP; ++i) {
        assert(mission_hal_command_poll(&out));
    }
    assert(!mission_hal_command_poll(&out));

    /* Consumer polls before the enqueue: queue is empty, count stays reserved
     * and matches the message that Put then enqueues. */
    s_put_hook = PUT_HOOK_CONSUME_BEFORE_ENQUEUE;
    s_put_hook_consumed = true;
    assert(mission_hal_command_post(&cmd));
    assert(!s_put_hook_consumed);
    assert(s_fake_cmd_count == 1U);
    s_put_hook = PUT_HOOK_NONE;
    for (i = 1U; i < FAKE_CMD_CAP; ++i) {
        assert(mission_hal_command_post(&cmd));
    }
    assert(!mission_hal_command_post(&cmd));
    for (i = 0U; i < FAKE_CMD_CAP; ++i) {
        assert(mission_hal_command_poll(&out));
    }
    assert(!mission_hal_command_poll(&out));
    assert(mission_hal_command_space() != 0U);
}

int main(void)
{
    test_protocol_port_calibration_lock_and_args();
    test_mission_hal_persist_lock();
    test_mission_hal_command_post_interleaving_and_rollback();
    puts("test_firmware_adapters PASS");
    return 0;
}
