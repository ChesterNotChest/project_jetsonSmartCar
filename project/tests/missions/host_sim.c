#include "host_sim.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mission/polyline_mission.h"
#include "mission/result_store.h"
#include "mission/route_store.h"

#define HOST_RX_CAP 4096U
#define HOST_TX_STREAM_CAP 16384U
#define HOST_PENDING_CAP 4096U
#define HOST_CTRL_Q_CAP 8U
#define HOST_CMD_Q_CAP 16U
#define HOST_SAMPLE_Q_CAP 4U
#define HOST_LINE_MAX 256U

static uint32_t s_now;

static uint8_t s_rx[HOST_RX_CAP];
static uint32_t s_rx_head;
static uint32_t s_rx_tail;
static uint32_t s_rx_count;

static bool s_uart_auto = true;
static bool s_uart_stall = false;
static uint8_t s_pending[HOST_PENDING_CAP];
static uint32_t s_pending_len;
static uint8_t s_tx_stream[HOST_TX_STREAM_CAP];
static uint32_t s_tx_stream_len;
static uint32_t s_tx_stream_read;
static uint32_t s_uart_completed;

static uint8_t s_ctrl_q[HOST_CTRL_Q_CAP][HOST_LINE_MAX];
static uint32_t s_ctrl_head;
static uint32_t s_ctrl_tail;
static uint32_t s_ctrl_count;
static uint8_t s_telemetry_msg[HOST_LINE_MAX];
static bool s_telemetry_full;

static mission_cmd_t s_cmd_q[HOST_CMD_Q_CAP];
static uint32_t s_cmd_head;
static uint32_t s_cmd_tail;
static uint32_t s_cmd_count;

static double s_pose_x;
static double s_pose_y;
static int32_t s_pose_heading = 90000;
static bool s_auto_motion = true;
static int32_t s_straight_speed;
static int32_t s_straight_heading = 90000;
static int32_t s_turn_rate;
static int32_t s_wheel_speed_max;
static int32_t s_stuck_speed;
static int32_t s_last_straight_speed;
static int32_t s_last_straight_heading;
static int32_t s_last_turn_rate;
static uint32_t s_stop_count;
static mission_fault_t s_motion_fault = MISSION_FAULT_NONE;
static uint32_t s_dt_max_us;
static bool s_dt_overrun;
static uint32_t s_rx_overflow_counter;
static uint32_t s_tx_dropped_counter;

static bool s_cal_calibrated = true;
static uint32_t s_cal_version = 1U;
static bool s_cal_complete = true;
static uint8_t s_cal_verified;
static mission_fault_t s_cal_fault = MISSION_FAULT_NONE;
static bool s_cal_test_active;
static bool s_cal_busy_override;
static uint32_t s_cal_dispatch_count;
static char s_last_cal_action[24];

static bool s_saved_valid;
static uint32_t s_saved_gen;
static uint32_t s_saved_slot;
static uint32_t s_saved_crc;
static uint32_t s_saved_version;
static uint8_t s_saved_complete;
static uint8_t s_saved_calibrated;
static uint8_t s_saved_verified;
static uint8_t s_saved_fault;

static bool s_sample_auto = true;
static bool s_sample_submit_fail;
static int16_t s_def_gas_adc = 2048;
static int16_t s_def_gas_permille = 500;
static uint8_t s_def_gas_q = (uint8_t)SAMPLE_QUALITY_OK;
static int16_t s_def_pm_adc = 100;
static int32_t s_def_pm_course = 16900;
static uint8_t s_def_pm_q = (uint8_t)SAMPLE_QUALITY_OK;
static mission_fault_t s_def_fault = MISSION_FAULT_NONE;
static mission_sample_result_t s_result_q[HOST_SAMPLE_Q_CAP];
static uint32_t s_result_head;
static uint32_t s_result_tail;
static uint32_t s_result_count;
static mission_sample_job_t s_last_job;
static bool s_have_last_job;
static uint32_t s_submit_count;
#define HOST_SAMPLE_PENDING_MAX 8U
static mission_sample_job_t s_pending_jobs[HOST_SAMPLE_PENDING_MAX];
static uint32_t s_pending_count;
static uint32_t s_cancel_calls;
static uint32_t s_last_cancel_run_id;
static uint32_t s_last_cancel_job_seq;
static bool s_have_last_cancel;

static void remove_pending_job(uint32_t run_id, uint32_t job_seq)
{
    uint32_t i;
    for (i = 0U; i < s_pending_count; ++i) {
        if (s_pending_jobs[i].run_id == run_id &&
            s_pending_jobs[i].job_seq == job_seq) {
            uint32_t j;
            for (j = i + 1U; j < s_pending_count; ++j) {
                s_pending_jobs[j - 1U] = s_pending_jobs[j];
            }
            s_pending_count--;
            return;
        }
    }
}

static int32_t round_i32(double v)
{
    return (int32_t)(v >= 0.0 ? v + 0.5 : v - 0.5);
}

static int32_t norm_heading(int32_t h)
{
    h %= 360000;
    if (h < 0) {
        h += 360000;
    }
    return h;
}

static int32_t parse_i32_arg(const char *s)
{
    if (s == NULL) {
        return 0;
    }
    return (int32_t)strtol(s, NULL, 10);
}

static uint32_t parse_u32_arg(const char *s)
{
    if (s == NULL) {
        return 0U;
    }
    return (uint32_t)strtoul(s, NULL, 10);
}

static void rx_push_byte(uint8_t b)
{
    if (s_rx_count >= HOST_RX_CAP) {
        return;
    }
    s_rx[s_rx_tail] = b;
    s_rx_tail = (s_rx_tail + 1U) % HOST_RX_CAP;
    s_rx_count++;
}

void host_sim_reset(void)
{
    memset(&s_now, 0, sizeof(s_now));
    s_rx_head = s_rx_tail = s_rx_count = 0U;
    s_rx_overflow_counter = 0U;
    s_tx_dropped_counter = 0U;
    s_uart_auto = true;
    s_uart_stall = false;
    s_pending_len = 0U;
    s_tx_stream_len = 0U;
    s_tx_stream_read = 0U;
    s_uart_completed = 0U;
    s_ctrl_head = s_ctrl_tail = s_ctrl_count = 0U;
    s_telemetry_full = false;
    s_cmd_head = s_cmd_tail = s_cmd_count = 0U;
    s_pose_x = 0.0;
    s_pose_y = 0.0;
    s_pose_heading = 90000;
    s_auto_motion = true;
    s_straight_speed = 0;
    s_straight_heading = 90000;
    s_turn_rate = 0;
    s_wheel_speed_max = 0;
    s_stuck_speed = 0;
    s_last_straight_speed = 0;
    s_last_straight_heading = 90000;
    s_last_turn_rate = 0;
    s_stop_count = 0U;
    s_motion_fault = MISSION_FAULT_NONE;
    s_dt_max_us = 0U;
    s_dt_overrun = false;
    s_cal_calibrated = true;
    s_cal_version = 1U;
    s_cal_complete = true;
    s_cal_verified = 0U;
    s_cal_fault = MISSION_FAULT_NONE;
    s_cal_test_active = false;
    s_cal_busy_override = false;
    s_cal_dispatch_count = 0U;
    s_last_cal_action[0] = '\0';
    s_saved_valid = false;
    s_saved_gen = 0U;
    s_saved_slot = 0U;
    s_saved_crc = 0U;
    s_saved_version = 0U;
    s_saved_complete = 0U;
    s_saved_calibrated = 0U;
    s_saved_verified = 0U;
    s_saved_fault = 0U;
    s_sample_auto = true;
    s_sample_submit_fail = false;
    s_def_gas_adc = 2048;
    s_def_gas_permille = 500;
    s_def_gas_q = (uint8_t)SAMPLE_QUALITY_OK;
    s_def_pm_adc = 100;
    s_def_pm_course = 16900;
    s_def_pm_q = (uint8_t)SAMPLE_QUALITY_OK;
    s_def_fault = MISSION_FAULT_NONE;
    s_result_head = s_result_tail = s_result_count = 0U;
    memset(&s_last_job, 0, sizeof(s_last_job));
    s_have_last_job = false;
    s_submit_count = 0U;
    memset(s_pending_jobs, 0, sizeof(s_pending_jobs));
    s_pending_count = 0U;
    s_cancel_calls = 0U;
    s_last_cancel_run_id = 0U;
    s_last_cancel_job_seq = 0U;
    s_have_last_cancel = false;
}

void host_sim_set_now(uint32_t now_ms)
{
    s_now = now_ms;
}

uint32_t host_sim_now(void)
{
    return s_now;
}

void host_sim_push_rx_bytes(const uint8_t *data, uint32_t len)
{
    uint32_t i;
    if (data == NULL) {
        return;
    }
    for (i = 0U; i < len; ++i) {
        rx_push_byte(data[i]);
    }
}

void host_sim_push_rx(const char *text)
{
    if (text != NULL) {
        host_sim_push_rx_bytes((const uint8_t *)text, (uint32_t)strlen(text));
    }
}

void host_sim_set_uart_auto_complete(bool enabled)
{
    s_uart_auto = enabled;
}

bool host_sim_uart_auto_complete(void)
{
    return s_uart_auto;
}

void host_sim_set_uart_stall_write(bool stall)
{
    s_uart_stall = stall;
}

static void stream_append(const uint8_t *data, uint32_t len)
{
    uint32_t room = HOST_TX_STREAM_CAP - s_tx_stream_len;
    if (room == 0U) {
        return;
    }
    if (len > room) {
        len = room;
    }
    memcpy(s_tx_stream + s_tx_stream_len, data, len);
    s_tx_stream_len += len;
}

void host_sim_uart_complete_all(void)
{
    if (s_pending_len == 0U) {
        return;
    }
    stream_append(s_pending, s_pending_len);
    s_uart_completed += s_pending_len;
    s_pending_len = 0U;
}

void host_sim_uart_discard_pending(void)
{
    s_pending_len = 0U;
}

bool host_sim_pop_tx_line(char *out, size_t cap)
{
    uint32_t pos;
    uint32_t start = s_tx_stream_read;
    uint32_t len;

    if (out == NULL || cap == 0U) {
        return false;
    }
    for (pos = start; pos < s_tx_stream_len; ++pos) {
        if (s_tx_stream[pos] == (uint8_t)'\n') {
            break;
        }
    }
    if (pos >= s_tx_stream_len) {
        return false;
    }
    len = pos - start;
    if ((size_t)len >= cap) {
        len = (uint32_t)cap - 1U;
    }
    memcpy(out, s_tx_stream + start, len);
    out[len] = '\0';
    s_tx_stream_read = pos + 1U;
    return true;
}

uint32_t host_sim_completed_bytes(void)
{
    return s_uart_completed;
}

/* ------------------------------------------------------------------------- */
/* protocol_port implementation                                               */
/* ------------------------------------------------------------------------- */

uint32_t route_port_now_ms(void)
{
    return s_now;
}

bool route_port_rx_read(uint8_t *byte)
{
    if (byte == NULL || s_rx_count == 0U) {
        return false;
    }
    *byte = s_rx[s_rx_head];
    s_rx_head = (s_rx_head + 1U) % HOST_RX_CAP;
    s_rx_count--;
    return true;
}

uint32_t route_port_tx_completed(void)
{
    return s_uart_completed;
}

uint32_t route_port_uart_write(const uint8_t *data, uint32_t len)
{
    uint32_t i;

    if (data == NULL || len == 0U || s_uart_stall) {
        return 0U;
    }
    if (s_uart_auto) {
        stream_append(data, len);
        s_uart_completed += len;
        return len;
    }
    if (s_pending_len + len > HOST_PENDING_CAP) {
        len = HOST_PENDING_CAP - s_pending_len;
    }
    for (i = 0U; i < len; ++i) {
        s_pending[s_pending_len++] = data[i];
    }
    return len;
}

void route_port_delay_ms(uint32_t ms)
{
    (void)ms;
}

void route_port_get_uart_counters(uint32_t *rx_overflow, uint32_t *tx_dropped)
{
    if (rx_overflow != NULL) {
        *rx_overflow = s_rx_overflow_counter;
    }
    if (tx_dropped != NULL) {
        *tx_dropped = s_tx_dropped_counter;
    }
}

static uint32_t msg_line_len(const uint8_t *msg)
{
    uint32_t i;
    for (i = 0U; i < HOST_LINE_MAX; ++i) {
        if (msg[i] == (uint8_t)'\n') {
            return i + 1U;
        }
        if (msg[i] == 0U) {
            return i;
        }
    }
    return HOST_LINE_MAX;
}

bool route_port_tx_control_put(const uint8_t *line, uint32_t len)
{
    if (line == NULL || len == 0U || len > HOST_LINE_MAX) {
        return false;
    }
    if (s_ctrl_count >= HOST_CTRL_Q_CAP) {
        return false;
    }
    memset(s_ctrl_q[s_ctrl_tail], 0, HOST_LINE_MAX);
    memcpy(s_ctrl_q[s_ctrl_tail], line, len);
    s_ctrl_tail = (s_ctrl_tail + 1U) % HOST_CTRL_Q_CAP;
    s_ctrl_count++;
    return true;
}

bool route_port_tx_control_get(uint8_t line[ROUTE_PORT_LINE_MAX], uint32_t *len)
{
    uint32_t n;
    if (line == NULL || len == NULL || s_ctrl_count == 0U) {
        return false;
    }
    n = msg_line_len(s_ctrl_q[s_ctrl_head]);
    if (n == 0U) {
        s_ctrl_head = (s_ctrl_head + 1U) % HOST_CTRL_Q_CAP;
        s_ctrl_count--;
        return false;
    }
    memcpy(line, s_ctrl_q[s_ctrl_head], n);
    *len = n;
    s_ctrl_head = (s_ctrl_head + 1U) % HOST_CTRL_Q_CAP;
    s_ctrl_count--;
    return true;
}

bool route_port_tx_telemetry_put(const uint8_t *line, uint32_t len)
{
    if (line == NULL || len == 0U || len > HOST_LINE_MAX || s_telemetry_full) {
        return false;
    }
    memset(s_telemetry_msg, 0, sizeof(s_telemetry_msg));
    memcpy(s_telemetry_msg, line, len);
    s_telemetry_full = true;
    return true;
}

bool route_port_tx_telemetry_get(uint8_t line[ROUTE_PORT_LINE_MAX],
                                 uint32_t *len)
{
    uint32_t n;
    if (line == NULL || len == NULL || !s_telemetry_full) {
        return false;
    }
    n = msg_line_len(s_telemetry_msg);
    memcpy(line, s_telemetry_msg, n);
    *len = n;
    s_telemetry_full = false;
    return n > 0U;
}

/* ------------------------------------------------------------------------- */
/* mission_hal implementation                                                 */
/* ------------------------------------------------------------------------- */

void mission_hal_motion_straight(int32_t speed_mm_s,
                                 int32_t target_heading_mdeg)
{
    s_straight_speed = speed_mm_s;
    s_straight_heading = target_heading_mdeg;
    s_turn_rate = 0;
    s_last_straight_speed = speed_mm_s;
    s_last_straight_heading = target_heading_mdeg;
    s_wheel_speed_max = speed_mm_s < 0 ? -speed_mm_s : speed_mm_s;
}

void mission_hal_motion_turn(int32_t turn_rate_mdeg_s)
{
    s_turn_rate = turn_rate_mdeg_s;
    s_straight_speed = 0;
    s_last_turn_rate = turn_rate_mdeg_s;
    if (turn_rate_mdeg_s != 0) {
        int32_t ws = (turn_rate_mdeg_s < 0 ? -turn_rate_mdeg_s
                                           : turn_rate_mdeg_s) /
                     500;
        if (ws < 20) {
            ws = 20;
        }
        s_wheel_speed_max = ws;
    } else {
        s_wheel_speed_max = 0;
    }
}

void mission_hal_motion_stop(void)
{
    s_straight_speed = 0;
    s_turn_rate = 0;
    s_wheel_speed_max = 0;
    s_last_straight_speed = 0;
    s_stop_count++;
}

void mission_hal_get_pose(mission_pose_t *pose)
{
    if (pose == NULL) {
        return;
    }
    pose->x_mm = round_i32(s_pose_x);
    pose->y_mm = round_i32(s_pose_y);
    pose->heading_mdeg = s_pose_heading;
}

void mission_hal_reset_pose(void)
{
    s_pose_x = 0.0;
    s_pose_y = 0.0;
    s_pose_heading = 90000;
}

void mission_hal_reset_run_stats(void)
{
    s_dt_max_us = 0U;
    s_dt_overrun = false;
}

int32_t mission_hal_linear_speed_mm_s(void)
{
    return s_wheel_speed_max;
}

int32_t mission_hal_max_wheel_speed_mm_s(void)
{
    if (s_stuck_speed > 0) {
        return s_stuck_speed;
    }
    return s_wheel_speed_max;
}

void mission_hal_get_calibration(mission_calibration_info_t *info)
{
    if (info == NULL) {
        return;
    }
    memset(info, 0, sizeof(*info));
    info->calibrated = s_cal_calibrated;
    info->calibration_version = s_cal_version;
    info->settle_speed_mm_s = 10U;
    info->max_speed_mm_s = 200U;
    info->fault = s_motion_fault != MISSION_FAULT_NONE ? s_motion_fault
                                                       : s_cal_fault;
}

bool mission_hal_calibration_test_active(void)
{
    return s_cal_test_active;
}

void mission_hal_get_dt_stats(uint32_t *max_interval_us, bool *overrun)
{
    if (max_interval_us != NULL) {
        *max_interval_us = s_dt_max_us;
    }
    if (overrun != NULL) {
        *overrun = s_dt_overrun;
    }
}

mission_fault_t mission_hal_motion_fault(void)
{
    return s_motion_fault;
}

void mission_hal_get_uart_counters(uint32_t *rx_overflow, uint32_t *tx_dropped)
{
    if (rx_overflow != NULL) {
        *rx_overflow = s_rx_overflow_counter;
    }
    if (tx_dropped != NULL) {
        *tx_dropped = s_tx_dropped_counter;
    }
}

bool mission_hal_sample_submit(const mission_sample_job_t *job)
{
    if (job == NULL) {
        return false;
    }
    s_submit_count++;
    s_last_job = *job;
    s_have_last_job = true;
    if (s_sample_submit_fail) {
        return false;
    }
    if (s_sample_auto) {
        mission_sample_result_t res;
        if (s_result_count >= HOST_SAMPLE_Q_CAP) {
            return true;
        }
        memset(&res, 0, sizeof(res));
        res.run_id = job->run_id;
        res.point_index = job->point_index;
        res.job_seq = job->job_seq;
        res.gas_adc = s_def_gas_adc;
        res.gas_permille = s_def_gas_permille;
        res.gas_quality = s_def_gas_q;
        res.pm_adc = s_def_pm_adc;
        res.pm_course_milli = s_def_pm_course;
        res.pm_quality = s_def_pm_q;
        res.fault_token = (uint8_t)s_def_fault;
        s_result_q[s_result_tail] = res;
        s_result_tail = (s_result_tail + 1U) % HOST_SAMPLE_Q_CAP;
        s_result_count++;
    } else {
        if (s_pending_count >= HOST_SAMPLE_PENDING_MAX) {
            return false;
        }
        s_pending_jobs[s_pending_count++] = *job;
    }
    return true;
}

bool mission_hal_sample_poll(mission_sample_result_t *out)
{
    if (out == NULL || s_result_count == 0U) {
        return false;
    }
    *out = s_result_q[s_result_head];
    s_result_head = (s_result_head + 1U) % HOST_SAMPLE_Q_CAP;
    s_result_count--;
    remove_pending_job(out->run_id, out->job_seq);
    return true;
}

void mission_hal_sample_cancel(uint32_t run_id, uint32_t job_seq)
{
    s_cancel_calls++;
    s_last_cancel_run_id = run_id;
    s_last_cancel_job_seq = job_seq;
    s_have_last_cancel = true;
    remove_pending_job(run_id, job_seq);
    /* Drop an already-published matching result as sampling_cancel does. */
    {
        uint32_t i;
        uint32_t kept = 0U;
        mission_sample_result_t copy[HOST_SAMPLE_Q_CAP];
        uint32_t c = 0U;
        for (i = 0U; i < s_result_count; ++i) {
            mission_sample_result_t r =
                s_result_q[(s_result_head + i) % HOST_SAMPLE_Q_CAP];
            if (!(r.run_id == run_id && r.job_seq == job_seq)) {
                copy[c++] = r;
            }
        }
        kept = c;
        s_result_head = 0U;
        s_result_tail = kept % HOST_SAMPLE_Q_CAP;
        s_result_count = kept;
        for (i = 0U; i < kept; ++i) {
            s_result_q[i] = copy[i];
        }
    }
}

uint32_t mission_hal_command_space(void)
{
    return s_cmd_count < HOST_CMD_Q_CAP ? 1U : 0U;
}

bool mission_hal_command_post(const mission_cmd_t *cmd)
{
    if (cmd == NULL || s_cmd_count >= HOST_CMD_Q_CAP) {
        return false;
    }
    s_cmd_q[s_cmd_tail] = *cmd;
    s_cmd_tail = (s_cmd_tail + 1U) % HOST_CMD_Q_CAP;
    s_cmd_count++;
    return true;
}

bool mission_hal_command_poll(mission_cmd_t *out)
{
    if (out == NULL || s_cmd_count == 0U) {
        return false;
    }
    *out = s_cmd_q[s_cmd_head];
    s_cmd_head = (s_cmd_head + 1U) % HOST_CMD_Q_CAP;
    s_cmd_count--;
    return true;
}

bool mission_hal_persist_execute(uint8_t action, mission_persist_result_t *out)
{
    route_port_calibration_result_t cr;
    const char *name;
    int rc;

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
    rc = route_port_calibration_dispatch(name, NULL, 0U, &cr);
    out->ok = cr.ok;
    (void)snprintf(out->action_name, sizeof(out->action_name), "%s",
                   cr.action_name[0] != '\0' ? cr.action_name : name);
    (void)snprintf(out->error_code, sizeof(out->error_code), "%s",
                   cr.error_code);
    (void)snprintf(out->payload, sizeof(out->payload), "%s", cr.payload);
    return rc == 0 && cr.ok;
}

/* ------------------------------------------------------------------------- */
/* Test helpers                                                               */
/* ------------------------------------------------------------------------- */

uint32_t host_sim_cmd_queue_count(void)
{
    return s_cmd_count;
}

void host_sim_fill_cmd_queue(void)
{
    uint32_t i;
    mission_cmd_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.kind = 0U;
    for (i = s_cmd_count; i < HOST_CMD_Q_CAP; ++i) {
        (void)mission_hal_command_post(&cmd);
    }
}

void host_sim_clear_cmd_queue(void)
{
    s_cmd_head = s_cmd_tail = s_cmd_count = 0U;
}

void host_sim_set_auto_motion(bool enabled)
{
    s_auto_motion = enabled;
}

void host_sim_set_pose(int32_t x_mm, int32_t y_mm, int32_t heading_mdeg)
{
    s_pose_x = (double)x_mm;
    s_pose_y = (double)y_mm;
    s_pose_heading = norm_heading(heading_mdeg);
}

void host_sim_get_pose(int32_t *x_mm, int32_t *y_mm, int32_t *heading_mdeg)
{
    mission_pose_t pose;
    mission_hal_get_pose(&pose);
    if (x_mm != NULL) {
        *x_mm = pose.x_mm;
    }
    if (y_mm != NULL) {
        *y_mm = pose.y_mm;
    }
    if (heading_mdeg != NULL) {
        *heading_mdeg = pose.heading_mdeg;
    }
}

void host_sim_step_motion(uint32_t dt_ms)
{
    if (s_auto_motion) {
        if (s_turn_rate != 0) {
            int64_t delta = (int64_t)s_turn_rate * (int64_t)dt_ms;
            s_pose_heading = norm_heading(s_pose_heading + (int32_t)(delta / 1000));
        }
        if (s_straight_speed != 0) {
            double angle = (double)s_straight_heading * 3.14159265358979323846 /
                           180000.0;
            double dist = (double)s_straight_speed * (double)dt_ms / 1000.0;
            s_pose_x += cos(angle) * dist;
            s_pose_y += sin(angle) * dist;
        }
    }
    s_dt_max_us += 0U;
}

void host_sim_set_motion_fault(mission_fault_t fault)
{
    s_motion_fault = fault;
}

void host_sim_set_dt_stats(uint32_t max_us, bool overrun)
{
    s_dt_max_us = max_us;
    s_dt_overrun = overrun;
}

void host_sim_set_stuck_wheel_speed(int32_t speed_mm_s)
{
    s_stuck_speed = speed_mm_s < 0 ? -speed_mm_s : speed_mm_s;
}

void host_sim_set_calibration_test_active(bool active)
{
    s_cal_test_active = active;
}

int32_t host_sim_last_straight_speed(void)
{
    return s_last_straight_speed;
}

int32_t host_sim_last_straight_heading(void)
{
    return s_last_straight_heading;
}

int32_t host_sim_last_turn_rate(void)
{
    return s_last_turn_rate;
}

uint32_t host_sim_stop_command_count(void)
{
    return s_stop_count;
}

void host_sim_set_calibration(bool calibrated, uint32_t version,
                              mission_fault_t fault)
{
    s_cal_calibrated = calibrated;
    s_cal_version = version;
    s_cal_fault = fault;
}

void host_sim_set_cal_complete(bool complete)
{
    s_cal_complete = complete;
}

bool host_sim_calibration_test_active(void)
{
    return s_cal_test_active;
}

uint32_t host_sim_cal_dispatch_count(void)
{
    return s_cal_dispatch_count;
}

const char *host_sim_last_cal_action(void)
{
    return s_last_cal_action;
}

void host_sim_set_cal_dispatch_busy_override(bool busy)
{
    s_cal_busy_override = busy;
}

void host_sim_set_saved_calibration(bool valid)
{
    if (valid) {
        s_saved_valid = true;
        s_saved_gen = 1U;
        s_saved_slot = 0U;
        s_saved_crc = 0x01020304U;
        s_saved_version = 7U;
        s_saved_complete = 1U;
        s_saved_calibrated = 1U;
        s_saved_verified = 0x0FU;
        s_saved_fault = 0U;
    } else {
        s_saved_valid = false;
    }
}

void host_sim_set_sample_auto(bool enabled)
{
    s_sample_auto = enabled;
}

void host_sim_set_sample_submit_fail(bool fail)
{
    s_sample_submit_fail = fail;
}

void host_sim_set_sample_default(int16_t gas_adc, int16_t gas_permille,
                                 uint8_t gas_q, int16_t pm_adc,
                                 int32_t pm_course, uint8_t pm_q,
                                 mission_fault_t fault)
{
    s_def_gas_adc = gas_adc;
    s_def_gas_permille = gas_permille;
    s_def_gas_q = gas_q;
    s_def_pm_adc = pm_adc;
    s_def_pm_course = pm_course;
    s_def_pm_q = pm_q;
    s_def_fault = fault;
}

bool host_sim_push_sample_result(const mission_sample_result_t *result)
{
    if (result == NULL || s_result_count >= HOST_SAMPLE_Q_CAP) {
        return false;
    }
    s_result_q[s_result_tail] = *result;
    s_result_tail = (s_result_tail + 1U) % HOST_SAMPLE_Q_CAP;
    s_result_count++;
    return true;
}

bool host_sim_last_sample_job(mission_sample_job_t *out)
{
    if (out == NULL || !s_have_last_job) {
        return false;
    }
    *out = s_last_job;
    return true;
}

uint32_t host_sim_sample_submit_count(void)
{
    return s_submit_count;
}

uint32_t host_sim_sample_cancel_calls(void)
{
    return s_cancel_calls;
}

bool host_sim_last_sample_cancel(uint32_t *run_id, uint32_t *job_seq)
{
    if (!s_have_last_cancel) {
        return false;
    }
    if (run_id != NULL) {
        *run_id = s_last_cancel_run_id;
    }
    if (job_seq != NULL) {
        *job_seq = s_last_cancel_job_seq;
    }
    return true;
}

uint32_t host_sim_sample_pending_count(void)
{
    return s_pending_count;
}

bool host_sim_sample_pending_job(uint32_t *run_id, uint32_t *job_seq)
{
    if (s_pending_count == 0U) {
        return false;
    }
    if (run_id != NULL) {
        *run_id = s_pending_jobs[0].run_id;
    }
    if (job_seq != NULL) {
        *job_seq = s_pending_jobs[0].job_seq;
    }
    return true;
}

void host_sim_set_uart_counters(uint32_t rx_overflow, uint32_t tx_dropped)
{
    s_rx_overflow_counter = rx_overflow;
    s_tx_dropped_counter = tx_dropped;
}

/* ------------------------------------------------------------------------- */
/* CALIBRATE dispatch mock                                                    */
/* ------------------------------------------------------------------------- */

static int cal_ok(route_port_calibration_result_t *out, const char *action,
                  const char *payload)
{
    out->ok = true;
    (void)snprintf(out->action_name, sizeof(out->action_name), "%s", action);
    out->error_code[0] = '\0';
    (void)snprintf(out->payload, sizeof(out->payload), "%s", payload);
    return 0;
}

static int cal_err(route_port_calibration_result_t *out, const char *action,
                   const char *code)
{
    out->ok = false;
    (void)snprintf(out->action_name, sizeof(out->action_name), "%s", action);
    (void)snprintf(out->error_code, sizeof(out->error_code), "%s", code);
    out->payload[0] = '\0';
    return -1;
}

static void cal_set_defaults(void)
{
    s_cal_calibrated = false;
    s_cal_version = 0U;
    s_cal_complete = false;
    s_cal_verified = 0U;
    s_cal_fault = MISSION_FAULT_NONE;
}

static uint32_t calc_test_timeout(const char *a, const char *b)
{
    double a_val = fabs((double)parse_i32_arg(a));
    double b_val = fabs((double)parse_i32_arg(b));
    double t;
    uint32_t result;
    if (b_val <= 0.0) {
        return 3000U;
    }
    t = ceil(a_val * 1000.0 / b_val);
    if (t * 3.0 > 3000.0) {
        result = (uint32_t)(t * 3.0);
    } else {
        result = 3000U;
    }
    return result;
}

int route_port_calibration_dispatch(const char *action,
                                    const char *const *args,
                                    uint32_t arg_count,
                                    route_port_calibration_result_t *out)
{
    char payload[ROUTE_PORT_CAL_PAYLOAD_MAX];
    int i;

    if (action == NULL || out == NULL) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    s_cal_dispatch_count++;
    (void)snprintf(s_last_cal_action, sizeof(s_last_cal_action), "%s", action);
    if (s_cal_busy_override) {
        return cal_err(out, action, "BUSY");
    }
    if (strcmp(action, "GET") == 0) {
        const char *section;
        if (arg_count < 1U || arg_count > 2U || args == NULL) {
            return cal_err(out, action, "BAD_FRAME");
        }
        section = args[0];
        if (strcmp(section, "STATUS") == 0) {
            (void)snprintf(payload, sizeof(payload), "STATUS|%lu|%u|%u|%u|%s",
                           (unsigned long)s_cal_version,
                           s_cal_complete ? 1U : 0U,
                           s_cal_calibrated ? 1U : 0U,
                           (unsigned)s_cal_verified,
                           mission_fault_name(s_cal_fault));
        } else if (strcmp(section, "MAP") == 0) {
            (void)snprintf(payload, sizeof(payload), "MAP|1|2|3|4");
        } else if (strcmp(section, "SIGNS") == 0) {
            (void)snprintf(payload, sizeof(payload),
                           "SIGNS|1|1|1|1|1|1|1|1");
        } else if (strcmp(section, "WHEEL") == 0) {
            int32_t wheel;
            if (arg_count != 2U) {
                return cal_err(out, action, "BAD_FRAME");
            }
            wheel = parse_i32_arg(args[1]);
            if (wheel < 0 || wheel > 3) {
                return cal_err(out, action, "RANGE");
            }
            (void)snprintf(payload, sizeof(payload), "WHEEL|%ld|5000|200|0|0",
                           (long)wheel);
        } else if (strcmp(section, "TURN") == 0) {
            (void)snprintf(payload, sizeof(payload), "TURN|1000|200|1000");
        } else if (strcmp(section, "LIMITS") == 0) {
            (void)snprintf(payload, sizeof(payload), "LIMITS|200|4000");
        } else if (strcmp(section, "TEST") == 0) {
            (void)snprintf(payload, sizeof(payload),
                           "TEST|IDLE|NONE|-1|0|0|0|0|0|0|0|0|NONE");
        } else {
            return cal_err(out, action, "BAD_ACTION");
        }
        return cal_ok(out, action, payload);
    }
    if (strcmp(action, "DIAG") == 0) {
        if (arg_count != 0U) {
            return cal_err(out, action, "BAD_FRAME");
        }
        if (!s_saved_valid) {
            (void)snprintf(payload, sizeof(payload),
                           "1|0|0|-1|00000000|0|0|%lu|%u|%u|%u|%s",
                           (unsigned long)s_cal_version,
                           s_cal_complete ? 1U : 0U,
                           s_cal_calibrated ? 1U : 0U,
                           (unsigned)s_cal_verified,
                           mission_fault_name(s_cal_fault));
        } else {
            (void)snprintf(payload, sizeof(payload),
                           "1|126|%lu|%lu|%08lX|%u|%u|%lu|%u|%u|%u|%s",
                           (unsigned long)s_saved_gen,
                           (unsigned long)s_saved_slot,
                           (unsigned long)s_saved_crc,
                           s_saved_slot == 0U ? 1U : 0U,
                           s_saved_slot == 1U ? 1U : 0U,
                           (unsigned long)s_cal_version,
                           s_cal_complete ? 1U : 0U,
                           s_cal_calibrated ? 1U : 0U,
                           (unsigned)s_cal_verified,
                           mission_fault_name(s_cal_fault));
        }
        return cal_ok(out, action, payload);
    }
    if (strcmp(action, "STOP") == 0) {
        if (arg_count != 0U) {
            return cal_err(out, action, "BAD_FRAME");
        }
        s_cal_test_active = false;
        return cal_ok(out, action, "1");
    }
    if (strcmp(action, "RESET") == 0) {
        if (arg_count != 0U) {
            return cal_err(out, action, "BAD_FRAME");
        }
        if (s_cal_test_active) {
            return cal_err(out, action, "BUSY");
        }
        cal_set_defaults();
        return cal_ok(out, action, "0");
    }
    if (strcmp(action, "DEFAULTS") == 0) {
        if (arg_count != 0U) {
            return cal_err(out, action, "BAD_FRAME");
        }
        if (s_cal_test_active) {
            return cal_err(out, action, "BUSY");
        }
        cal_set_defaults();
        return cal_ok(out, action, "0");
    }
    if (strcmp(action, "SAVE") == 0) {
        uint32_t gen;
        uint32_t slot;
        uint32_t crc;
        if (arg_count != 0U) {
            return cal_err(out, action, "BAD_FRAME");
        }
        if (s_cal_test_active) {
            return cal_err(out, action, "BUSY");
        }
        if (s_cal_fault != MISSION_FAULT_NONE) {
            return cal_err(out, action, "FAULT");
        }
        if (!s_cal_complete || !s_cal_calibrated) {
            return cal_err(out, action, "INCOMPLETE");
        }
        if (s_saved_valid && s_saved_version == s_cal_version &&
            s_saved_verified == s_cal_verified && s_saved_complete == 1U) {
            gen = s_saved_gen;
            slot = s_saved_slot;
            crc = s_saved_crc;
        } else {
            gen = s_saved_valid ? s_saved_gen + 1U : 1U;
            slot = s_saved_valid ? (1U - s_saved_slot) : 0U;
            crc = 0x10000000U + gen * 0x1111U;
            s_saved_valid = true;
            s_saved_gen = gen;
            s_saved_slot = slot;
            s_saved_crc = crc;
            s_saved_version = s_cal_version;
            s_saved_complete = 1U;
            s_saved_calibrated = 1U;
            s_saved_verified = s_cal_verified;
            s_saved_fault = (uint8_t)s_cal_fault;
        }
        (void)snprintf(payload, sizeof(payload), "%lu|%u",
                       (unsigned long)gen,
                       s_cal_calibrated ? 1U : 0U);
        (void)slot;
        (void)crc;
        return cal_ok(out, action, payload);
    }
    if (strcmp(action, "LOAD") == 0) {
        if (arg_count != 0U) {
            return cal_err(out, action, "BAD_FRAME");
        }
        if (s_cal_test_active) {
            return cal_err(out, action, "BUSY");
        }
        if (!s_saved_valid) {
            return cal_err(out, action, "NO_SAVED");
        }
        s_cal_version = s_saved_version;
        s_cal_complete = s_saved_complete != 0U;
        s_cal_calibrated = s_saved_calibrated != 0U;
        s_cal_verified = s_saved_verified;
        s_cal_fault = (mission_fault_t)s_saved_fault;
        (void)snprintf(payload, sizeof(payload), "%lu|%u",
                       (unsigned long)s_saved_gen,
                       s_cal_calibrated ? 1U : 0U);
        return cal_ok(out, action, payload);
    }
    if (strcmp(action, "CHECK") == 0) {
        if (arg_count != 0U) {
            return cal_err(out, action, "BAD_FRAME");
        }
        if (!s_cal_complete) {
            return cal_err(out, action, "INCOMPLETE");
        }
        s_cal_calibrated = (s_cal_fault == MISSION_FAULT_NONE);
        (void)snprintf(payload, sizeof(payload), "1|%u|%u",
                       s_cal_calibrated ? 1U : 0U,
                       (unsigned)s_cal_verified);
        return cal_ok(out, action, payload);
    }
    if (strcmp(action, "CLEAR_FAULT") == 0) {
        if (arg_count != 0U) {
            return cal_err(out, action, "BAD_FRAME");
        }
        if (s_cal_test_active) {
            return cal_err(out, action, "BUSY");
        }
        s_cal_fault = MISSION_FAULT_NONE;
        s_cal_calibrated = false;
        (void)snprintf(payload, sizeof(payload), "%u", 0U);
        return cal_ok(out, action, payload);
    }
    if (strcmp(action, "SET_VERSION") == 0 ||
        strcmp(action, "SET_MAP") == 0 ||
        strcmp(action, "SET_SIGNS") == 0 ||
        strcmp(action, "SET_WHEEL") == 0 ||
        strcmp(action, "SET_TURN") == 0 ||
        strcmp(action, "SET_LIMITS") == 0) {
        static const struct {
            const char *name;
            uint32_t argc;
        } set_actions[] = {
            {"SET_VERSION", 1U}, {"SET_MAP", 4U},   {"SET_SIGNS", 8U},
            {"SET_WHEEL", 5U},   {"SET_TURN", 3U},  {"SET_LIMITS", 2U},
        };
        uint32_t need = 0U;
        size_t k;
        if (s_cal_test_active) {
            return cal_err(out, action, "BUSY");
        }
        for (k = 0U; k < sizeof(set_actions) / sizeof(set_actions[0]); ++k) {
            if (strcmp(action, set_actions[k].name) == 0) {
                need = set_actions[k].argc;
                break;
            }
        }
        if (arg_count != need || args == NULL) {
            return cal_err(out, action, "BAD_FRAME");
        }
        if (strcmp(action, "SET_VERSION") == 0) {
            s_cal_version = parse_u32_arg(args[0]);
        }
        s_cal_calibrated = false;
        s_cal_verified = 0U;
        payload[0] = '\0';
        for (i = 0; i < (int)arg_count; ++i) {
            size_t used = strlen(payload);
            if (used + 1U < sizeof(payload)) {
                if (used > 0U) {
                    payload[used++] = '|';
                    payload[used] = '\0';
                }
                (void)snprintf(payload + used, sizeof(payload) - used, "%s",
                               args[i]);
            }
        }
        {
            size_t used = strlen(payload);
            if (used + 2U < sizeof(payload)) {
                payload[used] = '|';
                payload[used + 1U] = '0';
                payload[used + 2U] = '\0';
            }
        }
        return cal_ok(out, action, payload);
    }
    if (strcmp(action, "RAW") == 0 || strcmp(action, "WHEEL") == 0 ||
        strcmp(action, "STRAIGHT") == 0 || strcmp(action, "TURN") == 0) {
        uint32_t duration;
        if (arg_count != 3U) {
            return cal_err(out, action, "BAD_FRAME");
        }
        duration = parse_u32_arg(args[2]);
        (void)snprintf(payload, sizeof(payload), "%s|ACCEPTED|%lu", action,
                       (unsigned long)duration);
        return cal_ok(out, action, payload);
    }
    if (strcmp(action, "STRAIGHT_DISTANCE") == 0 ||
        strcmp(action, "TURN_ANGLE") == 0) {
        uint32_t timeout;
        if (arg_count != 2U) {
            return cal_err(out, action, "BAD_FRAME");
        }
        timeout = calc_test_timeout(args[0], args[1]);
        (void)snprintf(payload, sizeof(payload), "%s|ACCEPTED|%lu", action,
                       (unsigned long)timeout);
        return cal_ok(out, action, payload);
    }
    return cal_err(out, action, "BAD_ACTION");
}
