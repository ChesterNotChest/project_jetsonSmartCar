/*
 * Deterministic host platform for protocol/mission tests.
 *
 * Implements the mission_hal and protocol_port boundaries with a virtual
 * clock, virtual four-wheel motion, virtual sampling service, bounded queues,
 * controllable UART completion and a minimal CALIBRATE/Flash mock.
 */
#ifndef ROUTE_CAR_HOST_SIM_H
#define ROUTE_CAR_HOST_SIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mission/mission_hal.h"
#include "serial/protocol_port.h"

#ifdef __cplusplus
extern "C" {
#endif

void host_sim_reset(void);

/* Virtual clock and RX/TX transport. */
void host_sim_set_now(uint32_t now_ms);
uint32_t host_sim_now(void);
void host_sim_push_rx(const char *text);
void host_sim_push_rx_bytes(const uint8_t *data, uint32_t len);
void host_sim_set_uart_auto_complete(bool enabled);
bool host_sim_uart_auto_complete(void);
void host_sim_uart_complete_all(void);
void host_sim_uart_discard_pending(void);
bool host_sim_pop_tx_line(char *out, size_t cap);
uint32_t host_sim_completed_bytes(void);
void host_sim_set_uart_stall_write(bool stall);

/* Command queue helpers. */
uint32_t host_sim_cmd_queue_count(void);
void host_sim_fill_cmd_queue(void);
void host_sim_clear_cmd_queue(void);

/* Virtual motion. */
void host_sim_set_auto_motion(bool enabled);
void host_sim_set_pose(int32_t x_mm, int32_t y_mm, int32_t heading_mdeg);
void host_sim_get_pose(int32_t *x_mm, int32_t *y_mm, int32_t *heading_mdeg);
void host_sim_step_motion(uint32_t dt_ms);
void host_sim_set_motion_fault(mission_fault_t fault);
void host_sim_set_dt_stats(uint32_t max_us, bool overrun);
void host_sim_set_stuck_wheel_speed(int32_t speed_mm_s);
void host_sim_set_calibration_test_active(bool active);
int32_t host_sim_last_straight_speed(void);
int32_t host_sim_last_straight_heading(void);
int32_t host_sim_last_turn_rate(void);
uint32_t host_sim_stop_command_count(void);

/* Virtual calibration state (also used by CALIBRATE dispatch). */
void host_sim_set_calibration(bool calibrated, uint32_t version,
                              mission_fault_t fault);
void host_sim_set_cal_complete(bool complete);
bool host_sim_calibration_test_active(void);
uint32_t host_sim_cal_dispatch_count(void);
const char *host_sim_last_cal_action(void);
void host_sim_set_cal_dispatch_busy_override(bool busy);
void host_sim_set_saved_calibration(bool valid);

/* Virtual sampling. */
void host_sim_set_sample_auto(bool enabled);
void host_sim_set_sample_submit_fail(bool fail);
void host_sim_set_sample_default(int16_t gas_adc, int16_t gas_permille,
                                 uint8_t gas_q, int16_t pm_adc,
                                 int32_t pm_course, uint8_t pm_q,
                                 mission_fault_t fault);
bool host_sim_push_sample_result(const mission_sample_result_t *result);
bool host_sim_last_sample_job(mission_sample_job_t *out);
uint32_t host_sim_sample_submit_count(void);
uint32_t host_sim_sample_cancel_calls(void);
bool host_sim_last_sample_cancel(uint32_t *run_id, uint32_t *job_seq);
uint32_t host_sim_sample_pending_count(void);
bool host_sim_sample_pending_job(uint32_t *run_id, uint32_t *job_seq);

/* UART diagnostic counters returned to mission summary. */
void host_sim_set_uart_counters(uint32_t rx_overflow, uint32_t tx_dropped);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_HOST_SIM_H */
