/*
 * route_car four-wheel motion control, odometry and calibration test engine
 * (change 02).  Public interfaces used by change 03/04.
 */
#ifndef ROUTE_CAR_MOTION_CONTROL_H
#define ROUTE_CAR_MOTION_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

#include "calibration.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MOTION_WHEEL_COUNT 4U
#define MOTION_CONTROL_PERIOD_MS 10U
#define MOTION_CONTROL_OVERRUN_MS 20U
#define MOTION_CONTROL_OVERRUN_CYCLES 3U
#define MOTION_WHEEL_NO_COUNT_MS 500U
#define MOTION_INITIAL_HEADING_MDEG 90000
#define MOTION_PI_Q100000 314159
#define MOTION_SETTLE_SPEED_THRESHOLD_MM_S 10
#define MOTION_STRAIGHT_HEADING_CORR_MAX_MM_S 30
#define MOTION_STRAIGHT_HEADING_CORR_PERCENT 30
#define MOTION_STRAIGHT_DISTANCE_TOLERANCE_MM 20
#define MOTION_TURN_ANGLE_TOLERANCE_MDEG 3000

typedef enum {
    MOTION_MODE_STOP = 0,
    MOTION_MODE_STRAIGHT = 1,
    MOTION_MODE_TURN = 2,
    MOTION_MODE_CALIBRATION = 3,
} motion_mode_t;

typedef struct {
    int32_t target_mm_s;          /* signed logical wheel target */
    int32_t speed_mm_s;           /* estimated signed logical wheel speed */
    int32_t pwm_out;              /* signed logical PWM before motor_sign */
    int32_t physical_pwm;         /* signed physical M-channel pulse */
    int32_t encoder_delta;        /* logical counts this cycle (sign applied) */
    uint32_t nonzero_request_ms;  /* accumulated zero-count request time */
    uint8_t mapped_channel;       /* physical M1..M4 as 0..3 */
    uint8_t nonzero_request;
    uint8_t no_count;
    uint8_t reserved;
} motion_wheel_state_t;

typedef struct {
    bool calibrated;
    bool motor_ready;
    uint8_t fault;                /* motion_fault_t */
    uint8_t verified_mask;
    uint32_t calibration_version;
    int32_t settle_speed_threshold_mm_s;
    int32_t max_speed_mm_s;
    int32_t forward_scale_permille;
    int32_t turn_effective_track_mm;
    int32_t turn_scale_permille;
    int32_t pwm_max;
} motion_calibration_summary_t;

typedef struct {
    uint32_t tick_hz;
    uint32_t last_tick_delta;
    uint32_t last_dt_ms;
    uint32_t last_dt_us;
    uint32_t max_control_interval_us;
    uint32_t max_control_interval_ms;
    uint32_t consecutive_overruns;
    uint32_t overrun_cycles;
    uint32_t overrun_events;
    uint64_t cycle_count;
    bool control_overrun;
} motion_dt_stats_t;

/* Lifecycle: init configures motor/encoder, resets calibration state and
 * registers the calibration test backend. step runs one control cycle on
 * actual monotonic dt and returns the current monotonic time in ms. */
int motion_control_init(void);
uint32_t motion_control_step(void);
bool motion_control_is_initialized(void);
bool motion_motor_ready(void);
uint32_t motion_now_ms(void);

/* Motion targets from change 04. straight carries a target heading; turn is
 * in-place with positive CCW. stop clears targets and coasts all motors. */
void motion_cmd_straight(int32_t speed_mm_s, int32_t target_heading_mdeg);
void motion_cmd_turn(int32_t turn_rate_mdeg_s);
void motion_cmd_stop(void);

/* Pose / odometry snapshot. Heading is normalized to [0,360000) mdeg. */
void motion_get_pose(int32_t *x_mm, int32_t *y_mm, int32_t *heading_mdeg);
void motion_pose_reset(int32_t x_mm, int32_t y_mm, int32_t heading_mdeg);
void motion_reset_pose(int32_t x_mm, int32_t y_mm, int32_t heading_mdeg);

void motion_get_wheel_state(motion_wheel_state_t out[MOTION_WHEEL_COUNT]);
void motion_get_calibration_summary(motion_calibration_summary_t *out);
void motion_get_dt_stats(motion_dt_stats_t *out);
void motion_reset_dt_stats(void);

/* Calibration test backend used by calibration.c (single pending slot). */
int motion_calibration_submit(const calibration_motion_request_t *request);
void motion_calibration_request_stop(void);
bool motion_calibration_test_active(void);

/*
 * Weak consumer hook at the end of route_car_motion_step(): change 04
 * provides a strong mission_step(now_ms) to advance the route state machine
 * on the same motion-thread cycle. The weak default does nothing.
 */
void mission_step(uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_MOTION_CONTROL_H */
