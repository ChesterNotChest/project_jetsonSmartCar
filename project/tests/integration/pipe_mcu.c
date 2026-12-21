/*
 * Stdio process harness for C/Python protocol integration.
 *
 * Links the real protocol codec, route service, real protocol_port,
 * real mission core (route/result/polyline), real calibration core,
 * real calibration_persist and real dual-page flash_store.  Only the
 * hardware/HAL boundary is stubbed here: virtual clock, virtual four-wheel
 * motion, virtual sampling, virtual UART byte channel with optional short
 * writes, and a file-backed Flash BE-32 byte array.
 *
 * stdin  : raw bytes fed into the virtual USART1 RX ring
 * stdout : raw bytes shifted out of the virtual USART1 TX ring
 * stderr : harness diagnostics only (never protocol bytes)
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <math.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cmsis_os2.h"
#include "los_interrupt.h"
#include "mission/mission_hal.h"
#include "mission/polyline_mission.h"
#include "motion/calibration.h"
#include "motion/motion_control.h"
#include "platform/calibration_persist.h"
#include "platform/flash_store.h"
#include "serial/protocol_port.h"
#include "serial/route_service.h"
#include "serial/uart1_port.h"
#include "sampling/sampling.h"

/* ------------------------------------------------------------------------- */
/* Virtual clock / locks / queues                                           */
/* ------------------------------------------------------------------------- */

static uint32_t g_now_ms;
static uint32_t g_lock_depth;

uint32_t LOS_IntLock(void)
{
    return g_lock_depth++;
}

void LOS_IntRestore(uint32_t state)
{
    g_lock_depth = state;
}

osKernelState_t osKernelGetState(void) { return osKernelRunning; }
uint32_t osKernelGetTickCount(void) { return g_now_ms; }
uint32_t osKernelGetTickFreq(void) { return 1000U; }
osStatus_t osDelay(uint32_t ticks) { (void)ticks; return osOK; }
osStatus_t osDelayUntil(uint32_t ticks) { (void)ticks; return osOK; }

typedef struct {
    uint8_t lines[8][ROUTE_PORT_LINE_MAX];
    uint32_t len[8];
    uint32_t head;
    uint32_t tail;
    uint32_t count;
} fake_queue_t;

static fake_queue_t g_control_q;
static uint8_t g_telemetry_line[ROUTE_PORT_LINE_MAX];
static uint32_t g_telemetry_len;
static bool g_telemetry_full;

osMessageQueueId_t route_car_tx_control_queue(void)
{
    return (osMessageQueueId_t)&g_control_q;
}

osMessageQueueId_t route_car_tx_telemetry_queue(void)
{
    return (osMessageQueueId_t)&g_telemetry_line;
}

osStatus_t osMessageQueuePut(osMessageQueueId_t mq_id, const void *msg_ptr,
                             uint8_t msg_prio, uint32_t timeout)
{
    (void)msg_prio;
    (void)timeout;
    if (mq_id == (osMessageQueueId_t)&g_control_q) {
        if (g_control_q.count >= 8U) {
            return osErrorResource;
        }
        memcpy(g_control_q.lines[g_control_q.tail], msg_ptr, ROUTE_PORT_LINE_MAX);
        g_control_q.len[g_control_q.tail] = ROUTE_PORT_LINE_MAX;
        g_control_q.tail = (g_control_q.tail + 1U) % 8U;
        g_control_q.count++;
        return osOK;
    }
    if (mq_id == (osMessageQueueId_t)&g_telemetry_line) {
        if (g_telemetry_full) {
            return osErrorResource;
        }
        memcpy(g_telemetry_line, msg_ptr, ROUTE_PORT_LINE_MAX);
        g_telemetry_len = ROUTE_PORT_LINE_MAX;
        g_telemetry_full = true;
        return osOK;
    }
    return osErrorParameter;
}

osStatus_t osMessageQueueGet(osMessageQueueId_t mq_id, void *msg_ptr,
                             uint8_t *msg_prio, uint32_t timeout)
{
    (void)msg_prio;
    (void)timeout;
    if (mq_id == (osMessageQueueId_t)&g_control_q) {
        if (g_control_q.count == 0U) {
            return osErrorResource;
        }
        memcpy(msg_ptr, g_control_q.lines[g_control_q.head], ROUTE_PORT_LINE_MAX);
        g_control_q.head = (g_control_q.head + 1U) % 8U;
        g_control_q.count--;
        return osOK;
    }
    if (mq_id == (osMessageQueueId_t)&g_telemetry_line) {
        if (!g_telemetry_full) {
            return osErrorResource;
        }
        memcpy(msg_ptr, g_telemetry_line, ROUTE_PORT_LINE_MAX);
        g_telemetry_full = false;
        g_telemetry_len = 0U;
        return osOK;
    }
    return osErrorParameter;
}

/* ------------------------------------------------------------------------- */
/* File-backed Flash backend for real flash_store.c                          */
/* ------------------------------------------------------------------------- */

static uint8_t g_flash[FLASH_STORE_PAGE_BYTES * 2U];
static char g_flash_path[1024];
static bool g_flash_has_file;
static uint32_t g_flash_ops;
static int g_flash_fail_at;

static void flash_file_flush(void)
{
    FILE *fp;
    if (!g_flash_has_file) {
        return;
    }
    fp = fopen(g_flash_path, "wb");
    if (fp != NULL) {
        (void)fwrite(g_flash, 1U, sizeof(g_flash), fp);
        (void)fclose(fp);
    }
}

static void flash_file_load(void)
{
    FILE *fp;
    memset(g_flash, 0xFF, sizeof(g_flash));
    if (!g_flash_has_file) {
        return;
    }
    fp = fopen(g_flash_path, "rb");
    if (fp != NULL) {
        size_t n = fread(g_flash, 1U, sizeof(g_flash), fp);
        (void)n;
        (void)fclose(fp);
    }
}

static int flash_backend_read(uint32_t offset, void *data, size_t size)
{
    if (data == NULL || offset > sizeof(g_flash) || size > sizeof(g_flash) - offset) {
        return -1;
    }
    memcpy(data, g_flash + offset, size);
    return 0;
}

static int flash_backend_erase(uint32_t page)
{
    if (page > 1U) {
        return -1;
    }
    g_flash_ops++;
    if (g_flash_fail_at > 0 && (int)g_flash_ops == g_flash_fail_at) {
        return -1;
    }
    memset(g_flash + page * FLASH_STORE_PAGE_BYTES, 0xFF,
           FLASH_STORE_PAGE_BYTES);
    flash_file_flush();
    return 0;
}

static int flash_backend_program(uint32_t offset, uint32_t word)
{
    if ((offset & 3U) != 0U || offset > sizeof(g_flash) - 4U) {
        return -1;
    }
    g_flash_ops++;
    if (g_flash_fail_at > 0 && (int)g_flash_ops == g_flash_fail_at) {
        return -1;
    }
    memcpy(g_flash + offset, &word, sizeof(word));
    flash_file_flush();
    return 0;
}

void flash_store_at32_init(void)
{
    const flash_store_backend_t backend = {
        flash_backend_read,
        flash_backend_erase,
        flash_backend_program,
    };
    flash_store_init(&backend);
}

/* ------------------------------------------------------------------------- */
/* Virtual UART byte channel with optional short writes / baud timing         */
/* ------------------------------------------------------------------------- */

#define VIRTUAL_RX_CAP 8192U
#define VIRTUAL_TX_CAP 4096U

static uint8_t g_rx_buf[VIRTUAL_RX_CAP];
static uint32_t g_rx_head;
static uint32_t g_rx_tail;
static uint32_t g_rx_count;

static uint8_t g_tx_buf[VIRTUAL_TX_CAP];
static uint32_t g_tx_count;
static uint32_t g_tx_credit_milli;
static uint32_t g_tx_completed;
static uint32_t g_tx_ring_cap = 512U;
static uint32_t g_tx_max_write;
static bool g_stdout_closed;

static void rx_push(const uint8_t *data, uint32_t len)
{
    uint32_t i;
    for (i = 0U; i < len; ++i) {
        if (g_rx_count >= VIRTUAL_RX_CAP) {
            return;
        }
        g_rx_buf[g_rx_tail] = data[i];
        g_rx_tail = (g_rx_tail + 1U) % VIRTUAL_RX_CAP;
        g_rx_count++;
    }
}

bool uart1_read(uint8_t *byte)
{
    if (byte == NULL || g_rx_count == 0U) {
        return false;
    }
    *byte = g_rx_buf[g_rx_head];
    g_rx_head = (g_rx_head + 1U) % VIRTUAL_RX_CAP;
    g_rx_count--;
    return true;
}

uint32_t uart1_write(const uint8_t *data, uint32_t len)
{
    uint32_t room;
    uint32_t accept;

    if (data == NULL || len == 0U) {
        return 0U;
    }
    room = (g_tx_count >= g_tx_ring_cap) ? 0U : (g_tx_ring_cap - g_tx_count);
    if (g_tx_max_write > 0U && len > g_tx_max_write) {
        len = g_tx_max_write;
    }
    accept = (len < room) ? len : room;
    if (accept > 0U) {
        memcpy(g_tx_buf + g_tx_count, data, accept);
        g_tx_count += accept;
    }
    return accept;
}

uint32_t uart1_tx_completed(void) { return g_tx_completed; }
uint32_t uart1_tx_dropped(void) { return 0U; }
uint32_t uart1_rx_overflow(void) { return 0U; }

static void uart_tx_pump(uint32_t elapsed_ms)
{
    uint32_t budget;

    if (g_tx_count == 0U) {
        g_tx_credit_milli = 0U;
        return;
    }
    /* 115200 8N1 = 11520 bytes/s = 11.52 bytes/ms. */
    g_tx_credit_milli += elapsed_ms * 11520U;
    budget = g_tx_credit_milli / 1000U;
    g_tx_credit_milli %= 1000U;
    if (budget > g_tx_count) {
        budget = g_tx_count;
    }
    while (budget > 0U && !g_stdout_closed) {
        ssize_t written = write(STDOUT_FILENO, g_tx_buf, budget);
        if (written <= 0) {
            if (written < 0 && errno == EINTR) {
                continue;
            }
            g_stdout_closed = true;
            break;
        }
        memmove(g_tx_buf, g_tx_buf + written, g_tx_count - (uint32_t)written);
        g_tx_count -= (uint32_t)written;
        g_tx_completed += (uint32_t)written;
        budget -= (uint32_t)written;
    }
}

/* ------------------------------------------------------------------------- */
/* Virtual motion / sampling / command HAL                                    */
/* ------------------------------------------------------------------------- */

static double g_pose_x;
static double g_pose_y;
static int32_t g_pose_heading;
static int g_motion_mode; /* 0 stop, 1 straight, 2 turn */
static int32_t g_motion_speed;
static int32_t g_motion_turn_rate;
static int32_t g_motion_target_heading;

static mission_cmd_t g_cmd_q[16];
static uint32_t g_cmd_head;
static uint32_t g_cmd_tail;
static uint32_t g_cmd_count;

typedef struct {
    mission_sample_job_t job;
    mission_sample_result_t result;
} sample_pair_t;

static sample_pair_t g_sample_q[8];
static uint32_t g_sample_head;
static uint32_t g_sample_tail;
static uint32_t g_sample_count;
static bool g_wheel_busy;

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

static mission_fault_t map_motion_fault(uint8_t fault)
{
    if (fault == (uint8_t)MOTION_FAULT_WHEEL_NO_COUNT) {
        return MISSION_FAULT_WHEEL_NO_COUNT;
    }
    if (fault == (uint8_t)MOTION_FAULT_CONTROL_OVERRUN) {
        return MISSION_FAULT_CONTROL_OVERRUN;
    }
    return MISSION_FAULT_NONE;
}

static void motion_integrate(uint32_t dt_ms)
{
    if (g_motion_mode == 1) {
        double rad;
        g_pose_heading = norm_heading(g_motion_target_heading);
        rad = (double)g_pose_heading * (3.14159265358979323846 / 180000.0);
        g_pose_x += (double)g_motion_speed * cos(rad) * (double)dt_ms / 1000.0;
        g_pose_y += (double)g_motion_speed * sin(rad) * (double)dt_ms / 1000.0;
    } else if (g_motion_mode == 2) {
        g_pose_heading = norm_heading(
            g_pose_heading +
            (int32_t)(((int64_t)g_motion_turn_rate * (int64_t)dt_ms) / 1000));
    }
}

void mission_hal_motion_straight(int32_t speed_mm_s,
                                 int32_t target_heading_mdeg)
{
    g_motion_mode = speed_mm_s == 0 ? 0 : 1;
    g_motion_speed = speed_mm_s;
    g_motion_turn_rate = 0;
    g_motion_target_heading = target_heading_mdeg;
}

void mission_hal_motion_turn(int32_t turn_rate_mdeg_s)
{
    g_motion_mode = turn_rate_mdeg_s == 0 ? 0 : 2;
    g_motion_speed = 0;
    g_motion_turn_rate = turn_rate_mdeg_s;
}

void mission_hal_motion_stop(void)
{
    g_motion_mode = 0;
    g_motion_speed = 0;
    g_motion_turn_rate = 0;
}

void mission_hal_get_pose(mission_pose_t *pose)
{
    if (pose == NULL) {
        return;
    }
    pose->x_mm = round_i32(g_pose_x);
    pose->y_mm = round_i32(g_pose_y);
    pose->heading_mdeg = g_pose_heading;
}

void mission_hal_reset_pose(void)
{
    g_pose_x = 0.0;
    g_pose_y = 0.0;
    g_pose_heading = 90000;
    g_motion_mode = 0;
    g_motion_speed = 0;
    g_motion_turn_rate = 0;
}

void mission_hal_reset_run_stats(void) {}

int32_t mission_hal_linear_speed_mm_s(void)
{
    if (g_motion_mode == 1) {
        return g_motion_speed;
    }
    if (g_motion_mode == 2) {
        return g_motion_turn_rate / 500;
    }
    return 0;
}

int32_t mission_hal_max_wheel_speed_mm_s(void)
{
    int32_t v = mission_hal_linear_speed_mm_s();
    return v < 0 ? -v : v;
}

void mission_hal_get_calibration(mission_calibration_info_t *info)
{
    calibration_state_t state;
    if (info == NULL) {
        return;
    }
    memset(info, 0, sizeof(*info));
    calibration_get_state(&state);
    info->calibrated = state.calibrated != 0U;
    info->calibration_version = state.version;
    info->settle_speed_mm_s = (uint16_t)MOTION_SETTLE_SPEED_THRESHOLD_MM_S;
    info->max_speed_mm_s = state.max_speed_mm_s;
    info->fault = map_motion_fault(state.fault);
}

bool mission_hal_calibration_test_active(void)
{
    return calibration_test_is_active();
}

void mission_hal_get_dt_stats(uint32_t *max_interval_us, bool *overrun)
{
    if (max_interval_us != NULL) {
        *max_interval_us = 8000U;
    }
    if (overrun != NULL) {
        *overrun = false;
    }
}

mission_fault_t mission_hal_motion_fault(void)
{
    calibration_state_t state;
    calibration_get_state(&state);
    return map_motion_fault(state.fault);
}

void mission_hal_get_uart_counters(uint32_t *rx_overflow, uint32_t *tx_dropped)
{
    if (rx_overflow != NULL) {
        *rx_overflow = 0U;
    }
    if (tx_dropped != NULL) {
        *tx_dropped = 0U;
    }
}

bool mission_hal_sample_submit(const mission_sample_job_t *job)
{
    sample_pair_t *pair;
    if (job == NULL || g_sample_count >= 8U) {
        return false;
    }
    pair = &g_sample_q[g_sample_tail];
    memset(pair, 0, sizeof(*pair));
    pair->job = *job;
    pair->result.run_id = job->run_id;
    pair->result.point_index = job->point_index;
    pair->result.gas_quality = (uint8_t)SAMPLE_QUALITY_OK;
    pair->result.pm_quality = (uint8_t)SAMPLE_QUALITY_OK;
    pair->result.job_seq = job->job_seq;
    pair->result.gas_adc = 2048;
    pair->result.gas_permille = 500;
    pair->result.pm_adc = 100;
    pair->result.pm_course_milli = 16900;
    pair->result.fault_token = (uint8_t)SAMPLING_FAULT_NONE;
    g_sample_tail = (g_sample_tail + 1U) % 8U;
    g_sample_count++;
    return true;
}

bool mission_hal_sample_poll(mission_sample_result_t *out)
{
    if (out == NULL || g_sample_count == 0U) {
        return false;
    }
    *out = g_sample_q[g_sample_head].result;
    g_sample_head = (g_sample_head + 1U) % 8U;
    g_sample_count--;
    return true;
}

/* Minimal HAL stub for the host harness: the virtual sampler publishes its
 * result synchronously, so cancellation has no in-flight hardware to abort. */
void mission_hal_sample_cancel(uint32_t run_id, uint32_t job_seq)
{
    (void)run_id;
    (void)job_seq;
}

bool mission_hal_persist_execute(uint8_t action, mission_persist_result_t *out)
{
    calibration_result_t cr;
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
    rc = calibration_persist_command(name, &cr);
    out->ok = cr.ok;
    (void)snprintf(out->action_name, sizeof(out->action_name), "%s",
                   cr.action_name[0] != '\0' ? cr.action_name : name);
    (void)snprintf(out->error_code, sizeof(out->error_code), "%s",
                   cr.error_code);
    (void)snprintf(out->payload, sizeof(out->payload), "%s", cr.payload);
    return rc == 0;
}

uint32_t mission_hal_command_space(void)
{
    return g_cmd_count < 16U ? 1U : 0U;
}

bool mission_hal_command_post(const mission_cmd_t *cmd)
{
    if (cmd == NULL || g_cmd_count >= 16U) {
        return false;
    }
    g_cmd_q[g_cmd_tail] = *cmd;
    g_cmd_tail = (g_cmd_tail + 1U) % 16U;
    g_cmd_count++;
    return true;
}

bool mission_hal_command_poll(mission_cmd_t *out)
{
    if (out == NULL || g_cmd_count == 0U) {
        return false;
    }
    *out = g_cmd_q[g_cmd_head];
    g_cmd_head = (g_cmd_head + 1U) % 16U;
    g_cmd_count--;
    return true;
}

/* calibration_persist.c asks motion_control for wheel parking state. */
void motion_get_wheel_state(motion_wheel_state_t out[MOTION_WHEEL_COUNT])
{
    uint32_t i;
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out) * MOTION_WHEEL_COUNT);
    if (g_wheel_busy) {
        for (i = 0U; i < MOTION_WHEEL_COUNT; ++i) {
            out[i].pwm_out = 100;
            out[i].speed_mm_s = 50;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Process loop                                                               */
/* ------------------------------------------------------------------------- */

static uint32_t env_u32(const char *name, uint32_t fallback)
{
    const char *v = getenv(name);
    if (v == NULL || *v == '\0') {
        return fallback;
    }
    return (uint32_t)strtoul(v, NULL, 0);
}

int main(void)
{
    const char *flash_path = getenv("PIPE_MCU_FLASH");
    const char *debug = getenv("PIPE_MCU_DEBUG");
    uint32_t step_ms = env_u32("PIPE_MCU_STEP_MS", 10U);
    bool verbose = debug != NULL && *debug != '\0' && strcmp(debug, "0") != 0;

    if (step_ms == 0U) {
        step_ms = 10U;
    }
    g_tx_ring_cap = env_u32("PIPE_MCU_TX_RING", 512U);
    if (g_tx_ring_cap == 0U || g_tx_ring_cap > VIRTUAL_TX_CAP) {
        g_tx_ring_cap = VIRTUAL_TX_CAP;
    }
    g_tx_max_write = env_u32("PIPE_MCU_MAX_WRITE", 0U);
    g_flash_fail_at = (int)env_u32("PIPE_MCU_FLASH_FAIL_AT", 0U);
    g_wheel_busy = env_u32("PIPE_MCU_WHEEL_BUSY", 0U) != 0U;
    if (flash_path != NULL && *flash_path != '\0') {
        snprintf(g_flash_path, sizeof(g_flash_path), "%s", flash_path);
        g_flash_has_file = true;
    }
    flash_file_load();

    calibration_init();
    (void)route_car_calibration_restore();
    route_service_init();
    g_now_ms = 0U;

    if (verbose) {
        fprintf(stderr, "pipe_mcu start flash=%s max_write=%u ring=%u fail_at=%d\n",
                g_flash_has_file ? g_flash_path : "(memory)", g_tx_max_write,
                g_tx_ring_cap, g_flash_fail_at);
    }

    for (;;) {
        struct pollfd pfd;
        int pr;
        uint8_t inbuf[1024];
        ssize_t n;
        bool eof = false;

        pfd.fd = STDIN_FILENO;
        pfd.events = POLLIN;
        pfd.revents = 0;
        pr = poll(&pfd, 1, 1);
        if (pr > 0) {
            if ((pfd.revents & POLLIN) != 0) {
                n = read(STDIN_FILENO, inbuf, sizeof(inbuf));
                if (n > 0) {
                    rx_push(inbuf, (uint32_t)n);
                } else if (n == 0) {
                    eof = true;
                } else if (errno != EINTR) {
                    eof = true;
                }
            } else if ((pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
                eof = true;
            }
        }
        if (g_stdout_closed) {
            break;
        }
        g_now_ms += step_ms;
        uart_tx_pump(step_ms);
        motion_integrate(step_ms);
        mission_step(g_now_ms);
        route_service_poll(g_now_ms);
        route_service_tx_poll(g_now_ms);
        if (eof && g_rx_count == 0U) {
            /* Allow a last pending response to shift out before exiting. */
            int guard;
            for (guard = 0; guard < 64 && !g_stdout_closed; ++guard) {
                g_now_ms += step_ms;
                uart_tx_pump(step_ms);
                route_service_poll(g_now_ms);
                route_service_tx_poll(g_now_ms);
                if (g_tx_count == 0U) {
                    break;
                }
            }
            break;
        }
    }
    return 0;
}
