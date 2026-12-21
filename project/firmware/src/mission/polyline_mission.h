/*
 * route_car polyline mission state machine and serial command handoff.
 *
 * mission_step(now_ms) is called from the single motion thread (the platform
 * motion hook) every control period. Serial handlers run in the serial RX/TX
 * threads and interact only through bounded command/atomic STOP paths and
 * short-locked snapshots. All motor outputs are issued from mission_step via
 * the mission_hal motion calls.
 */
#ifndef ROUTE_CAR_POLYLINE_MISSION_H
#define ROUTE_CAR_POLYLINE_MISSION_H

#include <stdbool.h>
#include <stdint.h>

#include "mission/mission_hal.h"
#include "mission/mission_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    mission_state_t state;
    uint32_t route_id;
    uint32_t run_id;
    int32_t point_index; /* -1 when none */
    uint32_t countdown_ms;
    mission_fault_t fault;
    uint32_t calibrated;
    uint32_t calibration_version;
} mission_status_t;

typedef struct {
    uint32_t route_id;
    uint32_t run_id;
    mission_state_t state;
    uint32_t countdown_ms;
} mission_execute_info_t;

typedef enum {
    MISSION_EXEC_OK = 0,
    MISSION_EXEC_BUSY,
    MISSION_EXEC_FAULT,
    MISSION_EXEC_NOT_CALIBRATED,
    MISSION_EXEC_NO_ROUTE,
    MISSION_EXEC_STALE_ROUTE,
    MISSION_EXEC_STALE_RUN,
    MISSION_EXEC_BAD_RUN,
} mission_execute_result_t;

typedef enum {
    MISSION_STOP_OK = 0,
    MISSION_STOP_BAD_RUN,
    MISSION_STOP_STALE_RUN,
} mission_stop_result_t;

typedef enum {
    MISSION_CMD_NONE = 0,
    MISSION_CMD_ROUTE_COMMITTED = 1,
    MISSION_CMD_EXECUTE = 2,
    MISSION_CMD_CAL_PERSIST = 3,
} mission_cmd_kind_t;

void mission_init(void);
bool mission_init_done(void);

/* Motion-thread entry: drains serial_cmd_q, applies STOP, advances countdown
 * and the running sub-phases, writes result_store and issues motor commands. */
void mission_step(uint32_t now_ms);

/* Serial-thread query snapshot. */
void mission_get_status(uint32_t now_ms, mission_status_t *out);
bool mission_task_active(void);
mission_state_t mission_get_state(void);

/* Route transaction hook (called after route_store atomically commits). */
bool mission_on_route_committed(uint32_t route_id, uint32_t route_crc);
bool mission_command_space_available(void);

/* EXECUTE acceptance (idempotent for the current accepted run). */
mission_execute_result_t mission_accept_execute(uint32_t route_id,
                                                uint32_t run_id,
                                                uint32_t now_ms,
                                                mission_execute_info_t *out);

/* TX thread ACK completion/timeout notifications. */
void mission_notify_ack_sent(uint32_t run_id, uint32_t now_ms);
void mission_notify_ack_failed(uint32_t run_id, uint32_t now_ms);

/* Atomic STOP path: does not depend on serial_cmd_q or TX queue capacity. */
mission_stop_result_t mission_request_stop(uint32_t run_id, uint32_t *token);
bool mission_stop_applied(uint32_t token, mission_state_t *state_out);

/* Calibration service integration for fault latch clearing/check. */
void mission_on_calibration_fault_cleared(void);
void mission_on_calibration_checked(bool calibrated);

/* Persistence actions executed by mission_step on the motion thread through
 * serial_cmd_q; results are keyed by the returned token. */
bool mission_post_persist(uint8_t action, uint32_t *token);
bool mission_persist_result(uint32_t token, mission_persist_result_t *out);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_POLYLINE_MISSION_H */
