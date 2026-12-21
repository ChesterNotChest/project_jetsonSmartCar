/*
 * Firmware adaptation of the mission core to motion_control and sampling.
 */
#include "mission/mission_hal.h"

#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"
#include "mission/mission_lock.h"
#include "motion/motion_control.h"
#include "platform/calibration_persist.h"
#include "platform/route_car_resources.h"
#include "sampling/sampling.h"
#include "serial/uart1_port.h"

static volatile uint32_t s_cmd_outstanding;
static volatile bool s_cmd_tracking_ready;

static mission_fault_t map_motion_fault(uint8_t fault)
{
    switch (fault) {
    case (uint8_t)MOTION_FAULT_WHEEL_NO_COUNT:
        return MISSION_FAULT_WHEEL_NO_COUNT;
    case (uint8_t)MOTION_FAULT_CONTROL_OVERRUN:
        return MISSION_FAULT_CONTROL_OVERRUN;
    default:
        return MISSION_FAULT_NONE;
    }
}

static void ensure_cmd_tracking(void)
{
    if (!s_cmd_tracking_ready) {
        s_cmd_tracking_ready = true;
        s_cmd_outstanding = 0U;
    }
}

void mission_hal_motion_straight(int32_t speed_mm_s,
                                 int32_t target_heading_mdeg)
{
    motion_cmd_straight(speed_mm_s, target_heading_mdeg);
}

void mission_hal_motion_turn(int32_t turn_rate_mdeg_s)
{
    motion_cmd_turn(turn_rate_mdeg_s);
}

void mission_hal_motion_stop(void)
{
    motion_cmd_stop();
}

void mission_hal_get_pose(mission_pose_t *pose)
{
    if (pose == NULL) {
        return;
    }
    motion_get_pose(&pose->x_mm, &pose->y_mm, &pose->heading_mdeg);
}

void mission_hal_reset_pose(void)
{
    motion_reset_pose(0, 0, MOTION_INITIAL_HEADING_MDEG);
}

void mission_hal_reset_run_stats(void)
{
    motion_reset_dt_stats();
}

int32_t mission_hal_linear_speed_mm_s(void)
{
    motion_wheel_state_t wheels[MOTION_WHEEL_COUNT];
    int64_t sum = 0;
    uint32_t i;

    motion_get_wheel_state(wheels);
    for (i = 0U; i < MOTION_WHEEL_COUNT; ++i) {
        sum += (int64_t)wheels[i].speed_mm_s;
    }
    return (int32_t)(sum / (int64_t)MOTION_WHEEL_COUNT);
}

int32_t mission_hal_max_wheel_speed_mm_s(void)
{
    motion_wheel_state_t wheels[MOTION_WHEEL_COUNT];
    int32_t max_abs = 0;
    uint32_t i;

    motion_get_wheel_state(wheels);
    for (i = 0U; i < MOTION_WHEEL_COUNT; ++i) {
        int32_t v = wheels[i].speed_mm_s;
        if (v < 0) {
            v = -v;
        }
        if (v > max_abs) {
            max_abs = v;
        }
    }
    return max_abs;
}

void mission_hal_get_calibration(mission_calibration_info_t *info)
{
    motion_calibration_summary_t summary;

    if (info == NULL) {
        return;
    }
    memset(info, 0, sizeof(*info));
    motion_get_calibration_summary(&summary);
    info->calibrated = summary.calibrated;
    info->calibration_version = summary.calibration_version;
    info->settle_speed_mm_s =
        summary.settle_speed_threshold_mm_s > 0
            ? (uint16_t)summary.settle_speed_threshold_mm_s
            : (uint16_t)MOTION_SETTLE_SPEED_THRESHOLD_MM_S;
    info->max_speed_mm_s =
        summary.max_speed_mm_s > 0 ? (uint16_t)summary.max_speed_mm_s
                                   : (uint16_t)MISSION_SPEED_MAX_MM_S;
    info->fault = map_motion_fault(summary.fault);
}

bool mission_hal_calibration_test_active(void)
{
    return motion_calibration_test_active();
}

void mission_hal_get_dt_stats(uint32_t *max_interval_us, bool *overrun)
{
    motion_dt_stats_t stats;

    motion_get_dt_stats(&stats);
    if (max_interval_us != NULL) {
        *max_interval_us = stats.max_control_interval_us;
    }
    if (overrun != NULL) {
        *overrun = stats.control_overrun ||
                   stats.consecutive_overruns >= MOTION_CONTROL_OVERRUN_CYCLES;
    }
}

mission_fault_t mission_hal_motion_fault(void)
{
    motion_calibration_summary_t summary;

    motion_get_calibration_summary(&summary);
    return map_motion_fault(summary.fault);
}

void mission_hal_get_uart_counters(uint32_t *rx_overflow, uint32_t *tx_dropped)
{
    if (rx_overflow != NULL) {
        *rx_overflow = uart1_rx_overflow();
    }
    if (tx_dropped != NULL) {
        *tx_dropped = uart1_tx_dropped();
    }
}

bool mission_hal_sample_submit(const mission_sample_job_t *job)
{
    sampling_job_t sj;

    if (job == NULL) {
        return false;
    }
    memset(&sj, 0, sizeof(sj));
    sj.run_id = job->run_id;
    sj.job_seq = job->job_seq;
    sj.timestamp_ms = job->timestamp_ms;
    sj.x_mm = job->x_mm;
    sj.y_mm = job->y_mm;
    sj.heading_mdeg = job->heading_mdeg;
    sj.point_index = job->point_index;
    return sampling_request(&sj) == SAMPLING_OK;
}

bool mission_hal_sample_poll(mission_sample_result_t *out)
{
    sampling_result_t sr;

    if (out == NULL) {
        return false;
    }
    if (sampling_poll_result(&sr) != 1) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->run_id = sr.run_id;
    out->job_seq = sr.job_seq;
    out->point_index = sr.point_index;
    out->gas_quality = sr.gas_quality;
    out->pm_quality = sr.pm_quality;
    out->gas_adc = sr.gas_adc;
    out->gas_permille = sr.gas_permille;
    out->pm_adc = sr.pm_adc;
    out->pm_course_milli = sr.pm_course_milli;
    switch (sr.fault_token) {
    case (uint8_t)SAMPLING_FAULT_SAMPLE_TIMEOUT:
        out->fault_token = (uint8_t)MISSION_FAULT_SAMPLE_TIMEOUT;
        break;
    case (uint8_t)SAMPLING_FAULT_SAMPLE_INVALID:
        out->fault_token = (uint8_t)MISSION_FAULT_SAMPLE_INVALID;
        break;
    case (uint8_t)SAMPLING_FAULT_SAMPLE_CAPACITY:
        out->fault_token = (uint8_t)MISSION_FAULT_SAMPLE_CAPACITY;
        break;
    default:
        out->fault_token = (uint8_t)MISSION_FAULT_NONE;
        break;
    }
    return true;
}

void mission_hal_sample_cancel(uint32_t run_id, uint32_t job_seq)
{
    sampling_cancel(run_id, job_seq);
}

uint32_t mission_hal_command_space(void)
{
    uint32_t used;
    uint32_t key;

    ensure_cmd_tracking();
    if (route_car_serial_cmd_queue() == NULL) {
        return 0U;
    }
    key = mission_lock();
    used = s_cmd_outstanding;
    mission_unlock(key);
    return used < ROUTE_CAR_SERIAL_CMD_COUNT ? 1U : 0U;
}

bool mission_hal_command_post(const mission_cmd_t *cmd)
{
    osMessageQueueId_t q;
    uint32_t key;
    osStatus_t status;

    if (cmd == NULL) {
        return false;
    }
    ensure_cmd_tracking();
    q = route_car_serial_cmd_queue();
    if (q == NULL) {
        return false;
    }
    /* Reserve the slot before Put so a consumer that preempts inside Put
     * decrements a count that already includes this message. */
    key = mission_lock();
    if (s_cmd_outstanding >= ROUTE_CAR_SERIAL_CMD_COUNT) {
        mission_unlock(key);
        return false;
    }
    s_cmd_outstanding++;
    mission_unlock(key);
    status = osMessageQueuePut(q, cmd, 0U, 0U);
    if (status != osOK) {
        key = mission_lock();
        if (s_cmd_outstanding > 0U) {
            s_cmd_outstanding--;
        }
        mission_unlock(key);
        return false;
    }
    return true;
}

bool mission_hal_command_poll(mission_cmd_t *out)
{
    osMessageQueueId_t q;
    osStatus_t status;
    uint32_t key;

    if (out == NULL) {
        return false;
    }
    ensure_cmd_tracking();
    q = route_car_serial_cmd_queue();
    if (q == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    status = osMessageQueueGet(q, out, NULL, 0U);
    if (status != osOK) {
        return false;
    }
    key = mission_lock();
    if (s_cmd_outstanding > 0U) {
        s_cmd_outstanding--;
    }
    mission_unlock(key);
    return true;
}

bool mission_hal_persist_execute(uint8_t action, mission_persist_result_t *out)
{
    calibration_result_t cr;
    osMutexId_t mutex;
    const char *name;
    int rc;
    bool locked = false;

    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    memset(&cr, 0, sizeof(cr));
    if (action == MISSION_PERSIST_ACTION_SAVE) {
        name = "SAVE";
    } else if (action == MISSION_PERSIST_ACTION_LOAD) {
        name = "LOAD";
    } else if (action == MISSION_PERSIST_ACTION_DEFAULTS) {
        name = "DEFAULTS";
    } else {
        return false;
    }
    mutex = route_car_calibration_mutex();
    if (mutex != NULL && osMutexAcquire(mutex, osWaitForever) == osOK) {
        locked = true;
    } else {
        out->ok = false;
        (void)snprintf(out->action_name, sizeof(out->action_name), "%s",
                       name);
        (void)snprintf(out->error_code, sizeof(out->error_code), "%s",
                       "BUSY");
        return false;
    }
    rc = calibration_persist_command(name, &cr);
    if (locked) {
        (void)osMutexRelease(mutex);
    }
    out->ok = cr.ok;
    (void)snprintf(out->action_name, sizeof(out->action_name), "%s",
                   cr.action_name[0] != '\0' ? cr.action_name : name);
    (void)snprintf(out->error_code, sizeof(out->error_code), "%s",
                   cr.error_code);
    (void)snprintf(out->payload, sizeof(out->payload), "%s", cr.payload);
    return rc == 0;
}
