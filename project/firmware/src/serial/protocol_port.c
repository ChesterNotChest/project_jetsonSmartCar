/*
 * Firmware transport implementation for route_service.
 */
#include "serial/protocol_port.h"

#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"
#include "motion/calibration.h"
#include "motion/motion_control.h"
#include "platform/calibration_persist.h"
#include "platform/route_car_resources.h"
#include "serial/uart1_port.h"

static uint8_t s_tx_control_msg[ROUTE_PORT_LINE_MAX];
static uint8_t s_tx_telemetry_msg[ROUTE_PORT_LINE_MAX];

static uint32_t line_length(const uint8_t *line, uint32_t max_len)
{
    uint32_t i;

    for (i = 0U; i < max_len; ++i) {
        if (line[i] == (uint8_t)'\n') {
            return i + 1U;
        }
        if (line[i] == 0U) {
            return i;
        }
    }
    return max_len;
}

uint32_t route_port_now_ms(void)
{
    uint32_t hz = osKernelGetTickFreq();
    uint32_t tick = osKernelGetTickCount();

    if (hz == 0U || hz == 1000U) {
        return tick;
    }
    return (uint32_t)(((uint64_t)tick * 1000ULL) / (uint64_t)hz);
}

bool route_port_rx_read(uint8_t *byte)
{
    if (byte == NULL) {
        return false;
    }
    return uart1_read(byte);
}

uint32_t route_port_tx_completed(void)
{
    return uart1_tx_completed();
}

uint32_t route_port_uart_write(const uint8_t *data, uint32_t len)
{
    if (data == NULL || len == 0U) {
        return 0U;
    }
    return uart1_write(data, len);
}

void route_port_delay_ms(uint32_t ms)
{
    uint32_t ticks = ms == 0U ? 1U : route_car_ms_to_ticks(ms);
    (void)osDelay(ticks);
}

void route_port_get_uart_counters(uint32_t *rx_overflow, uint32_t *tx_dropped)
{
    if (rx_overflow != NULL) {
        *rx_overflow = uart1_rx_overflow();
    }
    if (tx_dropped != NULL) {
        *tx_dropped = uart1_tx_dropped();
    }
}

bool route_port_tx_control_put(const uint8_t *line, uint32_t len)
{
    osMessageQueueId_t q;

    if (line == NULL || len == 0U || len > ROUTE_PORT_LINE_MAX) {
        return false;
    }
    q = route_car_tx_control_queue();
    if (q == NULL) {
        return false;
    }
    memset(s_tx_control_msg, 0, sizeof(s_tx_control_msg));
    memcpy(s_tx_control_msg, line, len);
    return osMessageQueuePut(q, s_tx_control_msg, 0U, 0U) == osOK;
}

bool route_port_tx_control_get(uint8_t line[ROUTE_PORT_LINE_MAX], uint32_t *len)
{
    osMessageQueueId_t q;
    uint8_t msg[ROUTE_PORT_LINE_MAX];

    if (line == NULL || len == NULL) {
        return false;
    }
    q = route_car_tx_control_queue();
    if (q == NULL) {
        return false;
    }
    memset(msg, 0, sizeof(msg));
    if (osMessageQueueGet(q, msg, NULL, 0U) != osOK) {
        return false;
    }
    *len = line_length(msg, ROUTE_PORT_LINE_MAX);
    if (*len == 0U) {
        return false;
    }
    memcpy(line, msg, *len);
    return true;
}

bool route_port_tx_telemetry_put(const uint8_t *line, uint32_t len)
{
    osMessageQueueId_t q;

    if (line == NULL || len == 0U || len > ROUTE_PORT_LINE_MAX) {
        return false;
    }
    q = route_car_tx_telemetry_queue();
    if (q == NULL) {
        return false;
    }
    memset(s_tx_telemetry_msg, 0, sizeof(s_tx_telemetry_msg));
    memcpy(s_tx_telemetry_msg, line, len);
    return osMessageQueuePut(q, s_tx_telemetry_msg, 0U, 0U) == osOK;
}

bool route_port_tx_telemetry_get(uint8_t line[ROUTE_PORT_LINE_MAX],
                                 uint32_t *len)
{
    osMessageQueueId_t q;
    uint8_t msg[ROUTE_PORT_LINE_MAX];

    if (line == NULL || len == NULL) {
        return false;
    }
    q = route_car_tx_telemetry_queue();
    if (q == NULL) {
        return false;
    }
    memset(msg, 0, sizeof(msg));
    if (osMessageQueueGet(q, msg, NULL, 0U) != osOK) {
        return false;
    }
    *len = line_length(msg, ROUTE_PORT_LINE_MAX);
    if (*len == 0U) {
        return false;
    }
    memcpy(line, msg, *len);
    return true;
}

#ifndef ROUTE_CAR_HOST_TEST
static bool calibration_lock_acquire(osMutexId_t *mutex_out)
{
    osMutexId_t mutex = route_car_calibration_mutex();
    if (mutex == NULL) {
        return false;
    }
    if (osMutexAcquire(mutex, osWaitForever) != osOK) {
        return false;
    }
    *mutex_out = mutex;
    return true;
}

static void calibration_lock_release(osMutexId_t mutex)
{
    if (mutex != NULL) {
        (void)osMutexRelease(mutex);
    }
}
#else
static bool calibration_lock_acquire(osMutexId_t *mutex_out)
{
    *mutex_out = NULL;
    return true;
}

static void calibration_lock_release(osMutexId_t mutex)
{
    (void)mutex;
}
#endif

int route_port_calibration_dispatch(const char *action,
                                    const char *const *args,
                                    uint32_t arg_count,
                                    route_port_calibration_result_t *out)
{
    calibration_result_t cr;
    osMutexId_t mutex = NULL;
    int rc;

    if (action == NULL || out == NULL) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    memset(&cr, 0, sizeof(cr));
    if (strcmp(action, "GET") == 0 && arg_count == 1U && args && args[0] &&
        strcmp(args[0], "STALL") == 0) {
        motion_wheel_state_t wheels[MOTION_WHEEL_COUNT];
        unsigned mask = 0U;
        motion_get_wheel_state(wheels);
        for (unsigned i = 0; i < MOTION_WHEEL_COUNT; ++i) {
            if (wheels[i].no_count) {
                mask |= 1U << i;
            }
        }
        out->ok = true;
        (void)snprintf(out->action_name, sizeof(out->action_name), "GET");
        (void)snprintf(out->payload, sizeof(out->payload), "STALL|%u", mask);
        return 0;
    }
    if (strcmp(action, "SAVE") == 0 || strcmp(action, "LOAD") == 0 ||
        strcmp(action, "DEFAULTS") == 0) {
        /* Write persistence is executed only on the motion thread through
         * mission_hal_persist_execute(); reject direct RX-thread bypass. */
        out->ok = false;
        (void)snprintf(out->action_name, sizeof(out->action_name), "%s",
                       action);
        (void)snprintf(out->error_code, sizeof(out->error_code), "%s",
                       "BAD_ACTION");
        return -1;
    }
    if (strcmp(action, "DIAG") == 0 && arg_count != 0U) {
        out->ok = false;
        (void)snprintf(out->action_name, sizeof(out->action_name), "%s",
                       action);
        (void)snprintf(out->error_code, sizeof(out->error_code), "%s",
                       "BAD_FRAME");
        return -1;
    }
    if (!calibration_lock_acquire(&mutex)) {
        out->ok = false;
        (void)snprintf(out->action_name, sizeof(out->action_name), "%s",
                       action);
        (void)snprintf(out->error_code, sizeof(out->error_code), "%s",
                       "BUSY");
        return -1;
    }
    if (strcmp(action, "DIAG") == 0) {
        rc = calibration_persist_command(action, &cr);
    } else {
        rc = calibration_command(action, args, arg_count, &cr);
    }
    calibration_lock_release(mutex);
    out->ok = cr.ok;
    (void)snprintf(out->action_name, sizeof(out->action_name), "%s",
                   cr.action_name[0] != '\0' ? cr.action_name : action);
    (void)snprintf(out->error_code, sizeof(out->error_code), "%s",
                   cr.error_code);
    (void)snprintf(out->payload, sizeof(out->payload), "%s", cr.payload);
    return rc;
}
