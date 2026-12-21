/*
 * Firmware/host adaptation boundary for the mission core.
 *
 * Firmware implements these calls in mission_hal.c on top of motion_control
 * and sampling; host tests implement the same functions with a virtual clock,
 * virtual four-wheel motion and virtual sampling service.
 */
#ifndef ROUTE_CAR_MISSION_HAL_H
#define ROUTE_CAR_MISSION_HAL_H

#include <stdbool.h>
#include <stdint.h>

#include "mission/mission_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int32_t x_mm;
    int32_t y_mm;
    int32_t heading_mdeg;
} mission_pose_t;

typedef struct {
    bool calibrated;
    uint32_t calibration_version;
    uint16_t settle_speed_mm_s;
    uint16_t max_speed_mm_s;
    mission_fault_t fault; /* calibration/motion fault */
} mission_calibration_info_t;

typedef struct {
    uint8_t kind;
    uint8_t reserved0[3];
    uint32_t route_id;
    uint32_t run_id;
    uint32_t route_crc;
    uint32_t seq;
    uint8_t reserved1[12];
} mission_cmd_t;

_Static_assert(sizeof(mission_cmd_t) == 32U, "mission_cmd_t must fit serial_cmd_q");

typedef struct {
    uint32_t run_id;
    uint8_t point_index;
    uint8_t reserved[3];
    uint32_t job_seq;
    uint32_t timestamp_ms;
    int32_t x_mm;
    int32_t y_mm;
    int32_t heading_mdeg;
    uint8_t padding[12];
} mission_sample_job_t;

typedef struct {
    uint32_t run_id;
    uint8_t point_index;
    uint8_t gas_quality;
    uint8_t pm_quality;
    uint8_t reserved0;
    uint32_t job_seq;
    int16_t gas_adc;
    int16_t gas_permille;
    int16_t pm_adc;
    uint8_t reserved1[2];
    int32_t pm_course_milli;
    uint8_t fault_token;
    uint8_t reserved2[3];
    uint8_t padding[8];
} mission_sample_result_t;

/* Motion thread interface (only motion thread calls motor commands). */
void mission_hal_motion_straight(int32_t speed_mm_s,
                                 int32_t target_heading_mdeg);
void mission_hal_motion_turn(int32_t turn_rate_mdeg_s);
void mission_hal_motion_stop(void);
void mission_hal_get_pose(mission_pose_t *pose);
void mission_hal_reset_pose(void);
void mission_hal_reset_run_stats(void);
int32_t mission_hal_linear_speed_mm_s(void);
int32_t mission_hal_max_wheel_speed_mm_s(void);
void mission_hal_get_calibration(mission_calibration_info_t *info);
bool mission_hal_calibration_test_active(void);
void mission_hal_get_dt_stats(uint32_t *max_interval_us, bool *overrun);
mission_fault_t mission_hal_motion_fault(void);
void mission_hal_get_uart_counters(uint32_t *rx_overflow, uint32_t *tx_dropped);

/* Sampling thread interface via bounded 4x48 queues. */
bool mission_hal_sample_submit(const mission_sample_job_t *job);
bool mission_hal_sample_poll(mission_sample_result_t *out);
void mission_hal_sample_cancel(uint32_t run_id, uint32_t job_seq);

/* Bounded serial_cmd_q (16 x 32 bytes) handoff. */
uint32_t mission_hal_command_space(void);
bool mission_hal_command_post(const mission_cmd_t *cmd);
bool mission_hal_command_poll(mission_cmd_t *out);

/* Flash persistence executed on the motion thread (SAVE/LOAD/DEFAULTS). */
#define MISSION_PERSIST_ACTION_SAVE 1U
#define MISSION_PERSIST_ACTION_LOAD 2U
#define MISSION_PERSIST_ACTION_DEFAULTS 3U

typedef struct {
    bool ok;
    char action_name[24];
    char error_code[24];
    char payload[224];
} mission_persist_result_t;

bool mission_hal_persist_execute(uint8_t action,
                                 mission_persist_result_t *out);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_MISSION_HAL_H */
