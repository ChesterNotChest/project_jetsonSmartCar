/*
 * Transport and calibration boundary for the serial route service.
 *
 * Firmware implementation (serial/protocol_port.c) uses uart1_port,
 * route_car_tx_control_queue, route_car_tx_telemetry_queue, serial_cmd_q and
 * the calibration/persistence services. Host tests provide a virtual
 * implementation with a controllable clock, UART completion and queues.
 */
#ifndef ROUTE_CAR_PROTOCOL_PORT_H
#define ROUTE_CAR_PROTOCOL_PORT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ROUTE_PORT_LINE_MAX 256U
#define ROUTE_PORT_CAL_ACTION_MAX 24U
#define ROUTE_PORT_CAL_ERROR_MAX 24U
#define ROUTE_PORT_CAL_PAYLOAD_MAX 224U

typedef struct {
    bool ok;
    char action_name[ROUTE_PORT_CAL_ACTION_MAX];
    char error_code[ROUTE_PORT_CAL_ERROR_MAX];
    char payload[ROUTE_PORT_CAL_PAYLOAD_MAX];
} route_port_calibration_result_t;

uint32_t route_port_now_ms(void);
bool route_port_rx_read(uint8_t *byte);
uint32_t route_port_tx_completed(void);
uint32_t route_port_uart_write(const uint8_t *data, uint32_t len);
void route_port_delay_ms(uint32_t ms);
void route_port_get_uart_counters(uint32_t *rx_overflow, uint32_t *tx_dropped);

/* tx_control_q is 8 x 256 bytes; tx_telemetry_slot is 1 x 256 bytes. Lines
 * are whole NUL-padded frames including the trailing '\n'. */
bool route_port_tx_control_put(const uint8_t *line, uint32_t len);
bool route_port_tx_control_get(uint8_t line[ROUTE_PORT_LINE_MAX],
                               uint32_t *len);
bool route_port_tx_telemetry_put(const uint8_t *line, uint32_t len);
bool route_port_tx_telemetry_get(uint8_t line[ROUTE_PORT_LINE_MAX],
                                 uint32_t *len);

/* CALIBRATE dispatch: calibration_command for standard actions,
 * calibration_persist_command for SAVE/LOAD/DEFAULTS/DIAG. */
int route_port_calibration_dispatch(const char *action,
                                    const char *const *args,
                                    uint32_t arg_count,
                                    route_port_calibration_result_t *result);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_PROTOCOL_PORT_H */
