/*
 * route_car four-wheel motion control, actual-dt PI speed loop, encoder
 * odometry and calibration test engine (change 02).
 */
#include "motion_control.h"

#include <stddef.h>
#include <string.h>

#include "cmsis_os2.h"
#include "encoder.h"
#include "los_interrupt.h"
#include "motor_driver.h"
#include "wheel_map.h"

#define MOTION_KP_PULSE_PER_MM_S 20
#define MOTION_KI_DIV 20
#define MOTION_ASSIST_DELAY_US 80000U
#define MOTION_ASSIST_RAMP_US 200000U
#define MOTION_ASSIST_PWM 2200

#define MICRO_MDEG_PER_MDEG 1000LL
#define FULL_HEADING_MICRO_MDEG 360000000LL
#define NANO_MM_PER_MM 1000000LL
#define NANO_MM_PER_M (1000000000LL)
#define HEADING_RATIO_NUM 18000000000LL

#define MOTION_FAULT_CLEAR_WHEEL_MASK 0x0FU

typedef struct {
    int64_t x_nano_mm;
    int64_t y_nano_mm;
    int64_t heading_micro_mdeg;
} motion_pose_internal_t;

typedef struct {
    int64_t integral_q12;
    uint32_t nonzero_request_us;
    int32_t feedback_q12;
    int32_t actual_speed_mm_s;
    int32_t logical_pulse;
    int32_t physical_pulse;
    uint8_t nonzero_request;
    uint8_t no_count;
} motion_wheel_runtime_t;

typedef struct {
    calibration_motion_request_t request;
    uint64_t elapsed_us;
    int64_t enc_total[4];
    int64_t distance_nano_mm;
    int64_t heading_delta_micro_mdeg;
    int64_t start_heading_micro_mdeg;
} motion_test_runtime_t;

typedef struct {
    int64_t d_wheel_nano_mm[4];
    int64_t ds_nano_mm;
    int64_t dheading_micro_mdeg;
} motion_odom_delta_t;

static bool s_initialized;
static bool s_motor_ok;
static motion_pose_internal_t s_pose;
static motion_wheel_state_t s_wheel_state[MOTION_WHEEL_COUNT];
static motion_wheel_runtime_t s_wheel_rt[MOTION_WHEEL_COUNT];
static motion_dt_stats_t s_dt_stats;

static motion_mode_t s_cmd_mode;
static int32_t s_cmd_speed_mm_s;
static int32_t s_cmd_heading_mdeg;
static int32_t s_cmd_turn_rate_mdeg_s;

static bool s_pending_valid;
static calibration_motion_request_t s_pending_request;
static bool s_stop_requested;
static bool s_test_active;
static motion_test_runtime_t s_test;

static int32_t s_dist_remainder[4];
static uint32_t s_prev_counts_per_m[4];
static int64_t s_heading_remainder;
static uint32_t s_prev_track;
static uint32_t s_prev_turn_scale;

static uint32_t s_fault_wheel_mask;

static uint32_t s_last_tick;
static uint32_t s_last_tick_hz;
static bool s_have_last_tick;
static uint64_t s_tick_remainder;

static uint32_t motion_lock(void)
{
    return LOS_IntLock();
}

static void motion_unlock(uint32_t state)
{
    LOS_IntRestore(state);
}

static int32_t round_div_i64(int64_t numerator, int64_t denominator)
{
    if (denominator == 0) {
        return 0;
    }
    if (numerator >= 0) {
        return (int32_t)((numerator + denominator / 2) / denominator);
    }
    return (int32_t)((numerator - denominator / 2) / denominator);
}

static int32_t clamp_i32(int32_t value, int32_t low, int32_t high)
{
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static int32_t clamp_i64_to_i32(int64_t value)
{
    if (value > 2147483647LL) {
        return 2147483647;
    }
    if (value < -2147483648LL) {
        return -2147483647 - 1;
    }
    return (int32_t)value;
}

static int64_t normalize_heading_micro(int64_t heading)
{
    heading %= FULL_HEADING_MICRO_MDEG;
    if (heading < 0) {
        heading += FULL_HEADING_MICRO_MDEG;
    }
    return heading;
}

static int32_t normalize_heading_mdeg(int32_t heading)
{
    int64_t value = heading % 360000LL;
    if (value < 0) {
        value += 360000LL;
    }
    return (int32_t)value;
}

static int32_t heading_micro_to_mdeg(int64_t heading_micro)
{
    int64_t normalized = normalize_heading_micro(heading_micro);
    int64_t mdeg = (normalized + 500LL) / 1000LL;
    mdeg %= 360000LL;
    return (int32_t)mdeg;
}

static int32_t wrap_heading_error_mdeg(int32_t target_mdeg, int32_t heading_mdeg)
{
    int64_t error = (int64_t)normalize_heading_mdeg(target_mdeg) -
                    (int64_t)normalize_heading_mdeg(heading_mdeg);
    error %= 360000LL;
    if (error > 180000LL) {
        error -= 360000LL;
    } else if (error < -180000LL) {
        error += 360000LL;
    }
    return (int32_t)error;
}

static void stop_all_outputs(void)
{
    motor_driver_stop(false);
    memset(s_wheel_rt, 0, sizeof(s_wheel_rt));
    s_wheel_rt[0].integral_q12 = 0;
    s_wheel_rt[1].integral_q12 = 0;
    s_wheel_rt[2].integral_q12 = 0;
    s_wheel_rt[3].integral_q12 = 0;
}

static void clear_wheel_output_state(void)
{
    uint8_t i;
    uint32_t lock = motion_lock();

    for (i = 0U; i < MOTION_WHEEL_COUNT; i++) {
        s_wheel_state[i].target_mm_s = 0;
        s_wheel_state[i].pwm_out = 0;
        s_wheel_state[i].physical_pwm = 0;
        s_wheel_state[i].nonzero_request = 0U;
        s_wheel_state[i].no_count =
            (s_fault_wheel_mask & (1U << i)) != 0U ? 1U : 0U;
    }
    motion_unlock(lock);
}

static void publish_wheel_state(const int32_t logical_delta[4],
                                const int32_t target_mm_s[4],
                                const int32_t speed_mm_s[4],
                                const int32_t logical_pulse[4],
                                const int8_t motor_sign[4],
                                const uint8_t wheel_map[4],
                                uint8_t fault_mask)
{
    uint32_t lock = motion_lock();
    uint8_t i;

    for (i = 0U; i < MOTION_WHEEL_COUNT; i++) {
        s_wheel_state[i].target_mm_s = target_mm_s[i];
        s_wheel_state[i].speed_mm_s = speed_mm_s[i];
        s_wheel_state[i].pwm_out = logical_pulse[i];
        s_wheel_state[i].physical_pwm =
            logical_pulse[i] * (int32_t)motor_sign[i];
        s_wheel_state[i].encoder_delta = logical_delta[i];
        s_wheel_state[i].nonzero_request_ms =
            s_wheel_rt[i].nonzero_request_us / 1000U;
        s_wheel_state[i].mapped_channel =
            (wheel_map[i] >= 1U && wheel_map[i] <= 4U)
                ? (uint8_t)(wheel_map[i] - 1U)
                : 0U;
        s_wheel_state[i].nonzero_request = s_wheel_rt[i].nonzero_request;
        s_wheel_state[i].no_count =
            ((fault_mask & (1U << i)) != 0U ||
             s_wheel_rt[i].no_count != 0U) ? 1U : 0U;
    }
    motion_unlock(lock);
}

static void sin_cos_q30(int64_t angle_micro_mdeg, int64_t *sin_out,
                        int64_t *cos_out)
{
    static const int32_t atan_bam[30] = {
        134217728, 79233351, 41864727, 21251189, 10666833, 5338616,
        2669960, 1335061, 667541, 333772, 166886, 83443, 41722, 20861,
        10430, 5215, 2608, 1304, 652, 326, 163, 81, 41, 20, 10, 5, 3,
        1, 1, 0,
    };
    const int64_t k_inv_q30 = 652032874LL;
    uint64_t norm = (uint64_t)normalize_heading_micro(angle_micro_mdeg);
    uint64_t angle_bam = (norm * (1ULL << 30)) / 360000000ULL;
    uint32_t quadrant = (uint32_t)(angle_bam >> 28);
    int64_t z = (int64_t)(angle_bam & ((1ULL << 28) - 1ULL));
    int64_t x = k_inv_q30;
    int64_t y = 0;
    int64_t s0;
    int64_t c0;
    uint8_t i;

    for (i = 0U; i < 30U; i++) {
        int64_t x_shift;
        int64_t y_shift;
        if (z >= 0) {
            x_shift = y >> i;
            y_shift = x >> i;
            x -= x_shift;
            y += y_shift;
            z -= (int64_t)atan_bam[i];
        } else {
            x_shift = y >> i;
            y_shift = x >> i;
            x += x_shift;
            y -= y_shift;
            z += (int64_t)atan_bam[i];
        }
    }
    c0 = x;
    s0 = y;
    switch (quadrant) {
        case 0U:
            *sin_out = s0;
            *cos_out = c0;
            break;
        case 1U:
            *sin_out = c0;
            *cos_out = -s0;
            break;
        case 2U:
            *sin_out = -s0;
            *cos_out = -c0;
            break;
        default:
            *sin_out = -c0;
            *cos_out = s0;
            break;
    }
}

static int64_t multiply_q30(int64_t value, int64_t q30)
{
    int64_t product = value * q30;
    if (product >= 0) {
        return (product + (1LL << 29)) >> 30;
    }
    return -((-product + (1LL << 29)) >> 30);
}

static void odometry_update(const calibration_state_t *cal,
                            const int32_t logical_delta[4],
                            motion_odom_delta_t *out)
{
    int64_t wheel_nano[4];
    int64_t left;
    int64_t right;
    int64_t diff;
    int64_t heading_mid;
    int64_t sin_q30;
    int64_t cos_q30;
    int64_t denominator;
    int64_t numerator;
    uint32_t turn_track;
    uint32_t turn_scale;
    int64_t dx;
    int64_t dy;
    int64_t new_heading;
    int64_t pose_x;
    int64_t pose_y;
    int64_t pose_heading;
    uint32_t pose_lock;
    uint8_t i;

    memset(out, 0, sizeof(*out));
    if (cal == NULL) {
        return;
    }
    pose_lock = motion_lock();
    pose_x = s_pose.x_nano_mm;
    pose_y = s_pose.y_nano_mm;
    pose_heading = s_pose.heading_micro_mdeg;
    motion_unlock(pose_lock);
    for (i = 0U; i < MOTION_WHEEL_COUNT; i++) {
        uint32_t cpm = cal->counts_per_m[i];
        int64_t num;
        int64_t dist;
        if (cpm == 0U) {
            wheel_nano[i] = 0;
            out->d_wheel_nano_mm[i] = 0;
            continue;
        }
        if (s_prev_counts_per_m[i] != cpm) {
            s_prev_counts_per_m[i] = cpm;
            s_dist_remainder[i] = 0;
        }
        num = (int64_t)logical_delta[i] * NANO_MM_PER_M +
              (int64_t)s_dist_remainder[i];
        dist = num / (int64_t)cpm;
        s_dist_remainder[i] = (int32_t)(num % (int64_t)cpm);
        wheel_nano[i] = dist;
        out->d_wheel_nano_mm[i] = dist;
    }

    left = (wheel_nano[0] + wheel_nano[2]) / 2;
    right = (wheel_nano[1] + wheel_nano[3]) / 2;
    out->ds_nano_mm = (left + right) / 2;
    diff = right - left;

    turn_track = cal->turn_effective_track_mm;
    turn_scale = cal->turn_scale_permille;
    if (turn_track == 0U || turn_scale == 0U) {
        out->dheading_micro_mdeg = 0;
        return;
    }
    if (s_prev_track != turn_track || s_prev_turn_scale != turn_scale) {
        s_prev_track = turn_track;
        s_prev_turn_scale = turn_scale;
        s_heading_remainder = 0;
    }
    denominator = 314159LL * (int64_t)turn_track * (int64_t)turn_scale;
    numerator = diff * HEADING_RATIO_NUM + s_heading_remainder;
    out->dheading_micro_mdeg = numerator / denominator;
    s_heading_remainder = numerator % denominator;

    heading_mid = normalize_heading_micro(
        pose_heading + out->dheading_micro_mdeg / 2);
    sin_cos_q30(heading_mid, &sin_q30, &cos_q30);

    dx = multiply_q30(out->ds_nano_mm, cos_q30);
    dy = multiply_q30(out->ds_nano_mm, sin_q30);
    new_heading = normalize_heading_micro(
        pose_heading + out->dheading_micro_mdeg);

    {
        int64_t new_x = pose_x + dx;
        int64_t new_y = pose_y + dy;
        uint32_t lock = motion_lock();
        s_pose.x_nano_mm = new_x;
        s_pose.y_nano_mm = new_y;
        s_pose.heading_micro_mdeg = new_heading;
        motion_unlock(lock);
    }
}

static void fill_straight_targets(const calibration_state_t *cal,
                                  int32_t speed_mm_s,
                                  int32_t target_heading_mdeg,
                                  int32_t current_heading_mdeg,
                                  int32_t targets_milli[4])
{
    int32_t speed = clamp_i32(speed_mm_s,
                              -(int32_t)cal->max_speed_mm_s,
                              (int32_t)cal->max_speed_mm_s);
    int64_t base_milli;
    int32_t error_mdeg;
    int64_t correction_milli;
    int64_t correction_limit;
    int64_t left;
    int64_t right;
    int64_t max_milli = (int64_t)cal->max_speed_mm_s * 1000LL;

    if (speed == 0) {
        targets_milli[0] = 0;
        targets_milli[1] = 0;
        targets_milli[2] = 0;
        targets_milli[3] = 0;
        return;
    }
    base_milli = (int64_t)speed * (int64_t)cal->forward_scale_permille;
    error_mdeg = wrap_heading_error_mdeg(target_heading_mdeg,
                                         current_heading_mdeg);
    correction_milli = (int64_t)error_mdeg * 10LL;
    correction_limit = (speed < 0 ? -(int64_t)speed : (int64_t)speed) *
                       MOTION_STRAIGHT_HEADING_CORR_PERCENT * 10LL;
    if (correction_limit >
        (int64_t)MOTION_STRAIGHT_HEADING_CORR_MAX_MM_S * 1000LL) {
        correction_limit =
            (int64_t)MOTION_STRAIGHT_HEADING_CORR_MAX_MM_S * 1000LL;
    }
    if (correction_milli > correction_limit) {
        correction_milli = correction_limit;
    } else if (correction_milli < -correction_limit) {
        correction_milli = -correction_limit;
    }
    if (base_milli >= 0) {
        left = base_milli - correction_milli;
        right = base_milli + correction_milli;
    } else {
        left = base_milli + correction_milli;
        right = base_milli - correction_milli;
    }
    if (left > max_milli) {
        left = max_milli;
    } else if (left < -max_milli) {
        left = -max_milli;
    }
    if (right > max_milli) {
        right = max_milli;
    } else if (right < -max_milli) {
        right = -max_milli;
    }
    targets_milli[0] = (int32_t)left;
    targets_milli[1] = (int32_t)right;
    targets_milli[2] = (int32_t)left;
    targets_milli[3] = (int32_t)right;
}

static void fill_turn_targets(const calibration_state_t *cal,
                              int32_t turn_rate_mdeg_s,
                              int32_t targets_milli[4])
{
    int64_t rate = turn_rate_mdeg_s;
    int64_t abs_rate;
    int64_t numerator;
    int64_t v_milli;
    int64_t max_milli = (int64_t)cal->max_speed_mm_s * 1000LL;

    if (rate > 30000LL) {
        rate = 30000LL;
    } else if (rate < -30000LL) {
        rate = -30000LL;
    }
    abs_rate = (rate < 0) ? -rate : rate;
    numerator = abs_rate * 314159LL *
                (int64_t)cal->turn_effective_track_mm *
                (int64_t)cal->turn_scale_permille;
    v_milli = (numerator + (360000LL * 100000LL / 2)) /
              (360000LL * 100000LL);
    if (v_milli > max_milli) {
        v_milli = max_milli;
    }
    if (rate > 0) {
        targets_milli[0] = (int32_t)-v_milli;
        targets_milli[1] = (int32_t)v_milli;
        targets_milli[2] = (int32_t)-v_milli;
        targets_milli[3] = (int32_t)v_milli;
    } else if (rate < 0) {
        targets_milli[0] = (int32_t)v_milli;
        targets_milli[1] = (int32_t)-v_milli;
        targets_milli[2] = (int32_t)v_milli;
        targets_milli[3] = (int32_t)-v_milli;
    } else {
        targets_milli[0] = 0;
        targets_milli[1] = 0;
        targets_milli[2] = 0;
        targets_milli[3] = 0;
    }
}

static int32_t test_action_verified_mask(const motion_test_runtime_t *test)
{
    uint8_t i;

    switch (test->request.action) {
        case CAL_ACTION_RAW:
        case CAL_ACTION_WHEEL:
            if (test->request.wheel >= 0 && test->request.wheel < 4 &&
                test->enc_total[test->request.wheel] != 0) {
                return (int32_t)(1U << (uint32_t)test->request.wheel);
            }
            return 0;
        case CAL_ACTION_STRAIGHT:
        case CAL_ACTION_STRAIGHT_DISTANCE:
            for (i = 0U; i < 4U; i++) {
                if (test->enc_total[i] <= 0) {
                    return 0;
                }
            }
            return 0x0F;
        case CAL_ACTION_TURN:
        case CAL_ACTION_TURN_ANGLE: {
            int32_t direction =
                (test->request.action == CAL_ACTION_TURN)
                    ? test->request.value
                    : test->request.value;
            if (direction > 0) {
                return (test->enc_total[0] < 0 && test->enc_total[2] < 0 &&
                        test->enc_total[1] > 0 && test->enc_total[3] > 0)
                           ? 0x0F
                           : 0;
            }
            if (direction < 0) {
                return (test->enc_total[0] > 0 && test->enc_total[2] > 0 &&
                        test->enc_total[1] < 0 && test->enc_total[3] < 0)
                           ? 0x0F
                           : 0;
            }
            return 0;
        }
        default:
            return 0;
    }
}

static uint8_t test_involved_mask(const motion_test_runtime_t *test)
{
    switch (test->request.action) {
        case CAL_ACTION_RAW:
        case CAL_ACTION_WHEEL:
            if (test->request.wheel >= 0 && test->request.wheel < 4) {
                return (uint8_t)(1U << (uint32_t)test->request.wheel);
            }
            return 0U;
        case CAL_ACTION_STRAIGHT:
        case CAL_ACTION_TURN:
        case CAL_ACTION_STRAIGHT_DISTANCE:
        case CAL_ACTION_TURN_ANGLE:
            return 0x0FU;
        default:
            return 0U;
    }
}

static void update_test_progress(const motion_test_runtime_t *test)
{
    int32_t enc[4];
    int32_t distance_mm;
    int32_t heading_mdeg;
    uint32_t elapsed_ms;
    uint8_t i;

    for (i = 0U; i < 4U; i++) {
        enc[i] = clamp_i64_to_i32(test->enc_total[i]);
    }
    distance_mm = round_div_i64(test->distance_nano_mm, NANO_MM_PER_MM);
    heading_mdeg = round_div_i64(test->heading_delta_micro_mdeg,
                                 MICRO_MDEG_PER_MDEG);
    elapsed_ms = (uint32_t)(test->elapsed_us / 1000ULL);
    calibration_set_test_progress(enc, distance_mm, heading_mdeg, elapsed_ms);
}

static void compute_feedback(const calibration_state_t *cal,
                             const int32_t logical_delta[4],
                             uint64_t dt_us,
                             int32_t feedback_q12[4])
{
    uint8_t i;

    for (i = 0U; i < 4U; i++) {
        int64_t numerator;
        int64_t denominator;
        if (dt_us == 0ULL || cal->counts_per_m[i] == 0U) {
            feedback_q12[i] = 0;
            continue;
        }
        numerator = (int64_t)logical_delta[i] * 4096LL * 1000000000LL;
        denominator = (int64_t)cal->counts_per_m[i] * (int64_t)dt_us;
        if (denominator <= 0) {
            feedback_q12[i] = 0;
        } else if (numerator >= 0) {
            feedback_q12[i] =
                (int32_t)((numerator + denominator / 2) / denominator);
        } else {
            feedback_q12[i] =
                (int32_t)((numerator - denominator / 2) / denominator);
        }
    }
}

static uint32_t motion_tick_to_ms_u32(uint32_t tick, uint32_t tick_hz)
{
    uint64_t ms;
    if (tick_hz == 0U) {
        tick_hz = 1000U;
    }
    ms = ((uint64_t)tick * 1000ULL) / (uint64_t)tick_hz;
    if (ms > 0xFFFFFFFFULL) {
        return 0xFFFFFFFFU;
    }
    return (uint32_t)ms;
}

static void latch_fault_and_stop(motion_fault_t fault, bool test_active)
{
    stop_all_outputs();
    s_fault_wheel_mask = 0U;
    if (test_active) {
        calibration_fail_test(fault, true);
        s_test_active = false;
    } else {
        calibration_set_fault(fault);
    }
    {
        uint32_t lock = motion_lock();
        s_cmd_mode = MOTION_MODE_STOP;
        s_cmd_speed_mm_s = 0;
        s_cmd_turn_rate_mdeg_s = 0;
        s_pending_valid = false;
        motion_unlock(lock);
    }
}

int motion_control_init(void)
{
    uint32_t tick_hz;
    uint32_t lock;

    calibration_init();
    memset(&s_pose, 0, sizeof(s_pose));
    memset(s_wheel_state, 0, sizeof(s_wheel_state));
    memset(s_wheel_rt, 0, sizeof(s_wheel_rt));
    memset(&s_dt_stats, 0, sizeof(s_dt_stats));
    memset(s_dist_remainder, 0, sizeof(s_dist_remainder));
    memset(s_prev_counts_per_m, 0, sizeof(s_prev_counts_per_m));
    s_heading_remainder = 0;
    s_prev_track = 0U;
    s_prev_turn_scale = 0U;
    s_cmd_mode = MOTION_MODE_STOP;
    s_cmd_speed_mm_s = 0;
    s_cmd_heading_mdeg = MOTION_INITIAL_HEADING_MDEG;
    s_cmd_turn_rate_mdeg_s = 0;
    s_pending_valid = false;
    s_stop_requested = false;
    s_test_active = false;
    s_fault_wheel_mask = 0U;
    memset(&s_test, 0, sizeof(s_test));
    s_last_tick = 0U;
    s_last_tick_hz = 0U;
    s_have_last_tick = false;
    s_tick_remainder = 0ULL;
    s_motor_ok = false;
    s_initialized = false;

    tick_hz = osKernelGetTickFreq();
    if (tick_hz == 0U) {
        tick_hz = 1000U;
    }
    s_dt_stats.tick_hz = tick_hz;

    {
        calibration_motion_backend_t backend;
        backend.start = motion_calibration_submit;
        backend.stop = motion_calibration_request_stop;
        calibration_set_motion_backend(&backend);
    }

    if (motor_driver_init() != 0) {
        motor_driver_stop(false);
        return -1;
    }
    s_motor_ok = true;
    if (encoder_init() != 0) {
        motor_driver_stop(false);
        s_motor_ok = false;
        return -1;
    }
    encoder_clear_counts();

    lock = motion_lock();
    s_pose.x_nano_mm = 0;
    s_pose.y_nano_mm = 0;
    s_pose.heading_micro_mdeg =
        (int64_t)MOTION_INITIAL_HEADING_MDEG * MICRO_MDEG_PER_MDEG;
    s_dt_stats.last_tick_delta = 0U;
    s_dt_stats.last_dt_ms = 0U;
    s_dt_stats.last_dt_us = 0U;
    s_dt_stats.max_control_interval_us = 0U;
    s_dt_stats.max_control_interval_ms = 0U;
    s_dt_stats.consecutive_overruns = 0U;
    s_dt_stats.overrun_cycles = 0U;
    s_dt_stats.overrun_events = 0U;
    s_dt_stats.cycle_count = 0ULL;
    s_dt_stats.control_overrun = false;
    s_initialized = true;
    motion_unlock(lock);
    return 0;
}

bool motion_control_is_initialized(void)
{
    return s_initialized;
}

bool motion_motor_ready(void)
{
    return s_motor_ok && motor_driver_ready();
}

void motion_cmd_straight(int32_t speed_mm_s, int32_t target_heading_mdeg)
{
    uint32_t lock = motion_lock();

    if (!s_test_active && !s_pending_valid && !s_stop_requested) {
        if (speed_mm_s == 0) {
            s_cmd_mode = MOTION_MODE_STOP;
            s_cmd_speed_mm_s = 0;
            s_cmd_turn_rate_mdeg_s = 0;
        } else {
            s_cmd_mode = MOTION_MODE_STRAIGHT;
            s_cmd_speed_mm_s = speed_mm_s;
            s_cmd_heading_mdeg = normalize_heading_mdeg(target_heading_mdeg);
            s_cmd_turn_rate_mdeg_s = 0;
        }
    }
    motion_unlock(lock);
}

void motion_cmd_turn(int32_t turn_rate_mdeg_s)
{
    uint32_t lock = motion_lock();

    if (!s_test_active && !s_pending_valid && !s_stop_requested) {
        if (turn_rate_mdeg_s == 0) {
            s_cmd_mode = MOTION_MODE_STOP;
            s_cmd_speed_mm_s = 0;
            s_cmd_turn_rate_mdeg_s = 0;
        } else {
            s_cmd_mode = MOTION_MODE_TURN;
            s_cmd_speed_mm_s = 0;
            s_cmd_turn_rate_mdeg_s = turn_rate_mdeg_s;
        }
    }
    motion_unlock(lock);
}

void motion_cmd_stop(void)
{
    uint32_t lock = motion_lock();

    s_cmd_mode = MOTION_MODE_STOP;
    s_cmd_speed_mm_s = 0;
    s_cmd_turn_rate_mdeg_s = 0;
    motion_unlock(lock);
}

void motion_get_pose(int32_t *x_mm, int32_t *y_mm, int32_t *heading_mdeg)
{
    int64_t x_nano;
    int64_t y_nano;
    int64_t heading;
    uint32_t lock = motion_lock();

    x_nano = s_pose.x_nano_mm;
    y_nano = s_pose.y_nano_mm;
    heading = s_pose.heading_micro_mdeg;
    motion_unlock(lock);

    if (x_mm != NULL) {
        *x_mm = round_div_i64(x_nano, NANO_MM_PER_MM);
    }
    if (y_mm != NULL) {
        *y_mm = round_div_i64(y_nano, NANO_MM_PER_MM);
    }
    if (heading_mdeg != NULL) {
        *heading_mdeg = heading_micro_to_mdeg(heading);
    }
}

void motion_pose_reset(int32_t x_mm, int32_t y_mm, int32_t heading_mdeg)
{
    uint32_t lock = motion_lock();

    s_pose.x_nano_mm = (int64_t)x_mm * NANO_MM_PER_MM;
    s_pose.y_nano_mm = (int64_t)y_mm * NANO_MM_PER_MM;
    s_pose.heading_micro_mdeg =
        (int64_t)normalize_heading_mdeg(heading_mdeg) *
        MICRO_MDEG_PER_MDEG;
    memset(s_dist_remainder, 0, sizeof(s_dist_remainder));
    s_heading_remainder = 0;
    s_dt_stats.max_control_interval_us = 0U;
    s_dt_stats.max_control_interval_ms = 0U;
    s_dt_stats.cycle_count = 0ULL;
    motion_unlock(lock);
}

void motion_reset_pose(int32_t x_mm, int32_t y_mm, int32_t heading_mdeg)
{
    motion_pose_reset(x_mm, y_mm, heading_mdeg);
}

void motion_get_wheel_state(motion_wheel_state_t out[MOTION_WHEEL_COUNT])
{
    uint32_t lock;

    if (out == NULL) {
        return;
    }
    lock = motion_lock();
    memcpy(out, s_wheel_state, sizeof(s_wheel_state));
    motion_unlock(lock);
}

void motion_get_calibration_summary(motion_calibration_summary_t *out)
{
    calibration_state_t cal;

    if (out == NULL) {
        return;
    }
    calibration_get_state(&cal);
    memset(out, 0, sizeof(*out));
    out->calibrated = (cal.calibrated != 0U);
    out->motor_ready = motion_motor_ready();
    out->fault = cal.fault;
    out->verified_mask = cal.verified_mask;
    out->calibration_version = cal.version;
    out->settle_speed_threshold_mm_s = MOTION_SETTLE_SPEED_THRESHOLD_MM_S;
    out->max_speed_mm_s = (int32_t)cal.max_speed_mm_s;
    out->forward_scale_permille = (int32_t)cal.forward_scale_permille;
    out->turn_effective_track_mm = (int32_t)cal.turn_effective_track_mm;
    out->turn_scale_permille = (int32_t)cal.turn_scale_permille;
    out->pwm_max = (int32_t)cal.pwm_max;
}

void motion_get_dt_stats(motion_dt_stats_t *out)
{
    uint32_t lock;

    if (out == NULL) {
        return;
    }
    lock = motion_lock();
    *out = s_dt_stats;
    motion_unlock(lock);
}

void motion_reset_dt_stats(void)
{
    uint32_t lock = motion_lock();

    s_dt_stats.last_tick_delta = 0U;
    s_dt_stats.last_dt_ms = 0U;
    s_dt_stats.last_dt_us = 0U;
    s_dt_stats.max_control_interval_us = 0U;
    s_dt_stats.max_control_interval_ms = 0U;
    s_dt_stats.consecutive_overruns = 0U;
    s_dt_stats.overrun_cycles = 0U;
    s_dt_stats.overrun_events = 0U;
    s_dt_stats.cycle_count = 0ULL;
    s_dt_stats.control_overrun = false;
    motion_unlock(lock);
}

uint32_t motion_now_ms(void)
{
    uint32_t tick = osKernelGetTickCount();
    uint32_t hz = osKernelGetTickFreq();
    return motion_tick_to_ms_u32(tick, hz);
}

int motion_calibration_submit(const calibration_motion_request_t *request)
{
    uint32_t lock;

    if (request == NULL) {
        return 2;
    }
    lock = motion_lock();
    if (!s_initialized || !s_motor_ok || !motor_driver_ready()) {
        motion_unlock(lock);
        return 2;
    }
    if (s_pending_valid || s_test_active || s_stop_requested) {
        motion_unlock(lock);
        return 1;
    }
    s_pending_request = *request;
    s_pending_valid = true;
    motion_unlock(lock);
    return 0;
}

void motion_calibration_request_stop(void)
{
    uint32_t lock = motion_lock();

    if (s_pending_valid || s_test_active) {
        s_pending_valid = false;
        s_test_active = false;
        s_stop_requested = true;
    }
    motion_unlock(lock);
}

bool motion_calibration_test_active(void)
{
    bool active;
    uint32_t lock = motion_lock();

    active = s_pending_valid || s_test_active;
    motion_unlock(lock);
    return active;
}

uint32_t motion_control_step(void)
{
    calibration_state_t cal;
    motion_mode_t cmd_mode;
    int32_t cmd_speed;
    int32_t cmd_heading;
    int32_t cmd_turn_rate;
    int32_t logical_delta[4];
    int32_t targets_milli[4];
    int32_t raw_logical[4];
    int32_t target_mm_s[4];
    int32_t speed_mm_s[4];
    int32_t logical_pulse[4];
    int32_t feedback_q12[4];
    motion_odom_delta_t odom;
    uint32_t now_tick;
    uint32_t tick_hz;
    uint32_t delta_ticks;
    uint64_t dt_us = 0ULL;
    uint32_t dt_ms;
    uint32_t max_ms;
    bool overrun_cycle;
    bool overrun_fault = false;
    bool stop_now;
    bool start_test;
    calibration_motion_request_t start_request;
    int64_t start_heading_micro;
    int32_t heading_before_mdeg;
    bool outputs_allowed = true;
    uint32_t fault_mask = 0U;
    uint8_t i;
    uint32_t lock;

    memset(&cal, 0, sizeof(cal));
    memset(&odom, 0, sizeof(odom));
    memset(targets_milli, 0, sizeof(targets_milli));
    memset(raw_logical, 0, sizeof(raw_logical));
    memset(target_mm_s, 0, sizeof(target_mm_s));
    memset(speed_mm_s, 0, sizeof(speed_mm_s));
    memset(logical_pulse, 0, sizeof(logical_pulse));
    memset(feedback_q12, 0, sizeof(feedback_q12));
    memset(logical_delta, 0, sizeof(logical_delta));
    memset(&start_request, 0, sizeof(start_request));

    if (!s_initialized) {
        return motion_now_ms();
    }

    calibration_get_state(&cal);

    now_tick = osKernelGetTickCount();
    tick_hz = osKernelGetTickFreq();
    if (tick_hz == 0U) {
        tick_hz = 1000U;
    }

    /* Command/test handoff at the cycle boundary. */
    stop_now = false;
    start_test = false;
    start_heading_micro = 0;
    lock = motion_lock();
    cmd_mode = s_cmd_mode;
    cmd_speed = s_cmd_speed_mm_s;
    cmd_heading = s_cmd_heading_mdeg;
    cmd_turn_rate = s_cmd_turn_rate_mdeg_s;
    if (s_stop_requested) {
        stop_now = true;
        s_stop_requested = false;
        s_pending_valid = false;
        if (s_test_active) {
            s_test_active = false;
        }
    } else if (s_pending_valid && !s_test_active) {
        start_test = true;
        start_request = s_pending_request;
        s_pending_valid = false;
        s_test_active = true;
        start_heading_micro = s_pose.heading_micro_mdeg;
        s_cmd_mode = MOTION_MODE_STOP;
        s_cmd_speed_mm_s = 0;
        s_cmd_turn_rate_mdeg_s = 0;
    }
    heading_before_mdeg = heading_micro_to_mdeg(s_pose.heading_micro_mdeg);
    motion_unlock(lock);

    if (start_test) {
        memset(&s_test, 0, sizeof(s_test));
        s_test.request = start_request;
        s_test.start_heading_micro_mdeg = start_heading_micro;
    }

    if (s_dt_stats.tick_hz != tick_hz) {
        s_dt_stats.tick_hz = tick_hz;
    }
    {
        uint64_t numerator;
        uint32_t dt_us_clamped;

        if (!s_have_last_tick || s_last_tick_hz != tick_hz) {
            s_last_tick = now_tick;
            s_last_tick_hz = tick_hz;
            s_have_last_tick = true;
            s_tick_remainder = 0ULL;
            delta_ticks = 0U;
            dt_us = 0ULL;
        } else {
            delta_ticks = (uint32_t)(now_tick - s_last_tick);
            s_last_tick = now_tick;
            numerator = (uint64_t)delta_ticks * 1000000ULL +
                        s_tick_remainder;
            dt_us = numerator / (uint64_t)tick_hz;
            s_tick_remainder = numerator % (uint64_t)tick_hz;
        }
        dt_ms = (uint32_t)(dt_us / 1000ULL);
        dt_us_clamped =
            (dt_us > 0xFFFFFFFFULL ? 0xFFFFFFFFU : (uint32_t)dt_us);
        if (s_dt_stats.max_control_interval_us < dt_us_clamped) {
            s_dt_stats.max_control_interval_us = dt_us_clamped;
        }
        max_ms = (s_dt_stats.max_control_interval_us + 999U) / 1000U;
        s_dt_stats.last_tick_delta = delta_ticks;
        s_dt_stats.last_dt_ms = dt_ms;
        s_dt_stats.last_dt_us = dt_us_clamped;
        s_dt_stats.max_control_interval_ms = max_ms;
        s_dt_stats.cycle_count++;
    }

    overrun_cycle = (dt_us > 20000ULL);
    if (overrun_cycle) {
        s_dt_stats.consecutive_overruns++;
        s_dt_stats.overrun_cycles++;
        if (s_dt_stats.consecutive_overruns >=
            MOTION_CONTROL_OVERRUN_CYCLES) {
            if (!s_dt_stats.control_overrun) {
                s_dt_stats.overrun_events++;
            }
            s_dt_stats.control_overrun = true;
            overrun_fault = true;
        }
    } else {
        s_dt_stats.consecutive_overruns = 0U;
    }

    if (stop_now) {
        stop_all_outputs();
        clear_wheel_output_state();
        publish_wheel_state(logical_delta, target_mm_s, speed_mm_s,
                            logical_pulse, cal.motor_sign, cal.wheel_map,
                            0U);
        return motion_now_ms();
    }

    if (cal.fault == (uint8_t)MOTION_FAULT_NONE) {
        s_fault_wheel_mask = 0U;
        if (!overrun_fault) {
            s_dt_stats.control_overrun = false;
        }
    }

    encoder_read_logical(cal.wheel_map, cal.encoder_sign, logical_delta);
    odometry_update(&cal, logical_delta, &odom);

    if (start_test) {
        s_test.elapsed_us = 0ULL;
        s_test.enc_total[0] = 0;
        s_test.enc_total[1] = 0;
        s_test.enc_total[2] = 0;
        s_test.enc_total[3] = 0;
        s_test.distance_nano_mm = 0;
        s_test.heading_delta_micro_mdeg = 0;
    }

    if (overrun_fault) {
        latch_fault_and_stop(MOTION_FAULT_CONTROL_OVERRUN,
                             s_test_active || calibration_test_is_active());
        clear_wheel_output_state();
        publish_wheel_state(logical_delta, target_mm_s, speed_mm_s,
                            logical_pulse, cal.motor_sign, cal.wheel_map,
                            0U);
        return motion_now_ms();
    }

    if (!s_motor_ok || !motor_driver_ready() || cal.complete == 0U ||
        !calibration_params_valid(&cal)) {
        if (s_test_active) {
            calibration_fail_test(MOTION_FAULT_CONTROL_OVERRUN, true);
            s_test_active = false;
        }
        stop_all_outputs();
        clear_wheel_output_state();
        publish_wheel_state(logical_delta, target_mm_s, speed_mm_s,
                            logical_pulse, cal.motor_sign, cal.wheel_map,
                            0U);
        return motion_now_ms();
    }
    if (cal.fault != (uint8_t)MOTION_FAULT_NONE) {
        if (s_test_active) {
            calibration_fail_test((motion_fault_t)cal.fault, true);
            s_test_active = false;
        }
        stop_all_outputs();
        clear_wheel_output_state();
        publish_wheel_state(logical_delta, target_mm_s, speed_mm_s,
                            logical_pulse, cal.motor_sign, cal.wheel_map,
                            (uint8_t)s_fault_wheel_mask);
        return motion_now_ms();
    }

    compute_feedback(&cal, logical_delta, dt_us, feedback_q12);
    for (i = 0U; i < 4U; i++) {
        s_wheel_rt[i].feedback_q12 = feedback_q12[i];
        s_wheel_rt[i].actual_speed_mm_s =
            round_div_i64(feedback_q12[i], 4096);
        speed_mm_s[i] = s_wheel_rt[i].actual_speed_mm_s;
    }

    if (s_test_active) {
        uint64_t limit_us = (uint64_t)s_test.request.duration_ms * 1000ULL;
        bool complete = false;
        bool timeout = false;

        s_test.elapsed_us += dt_us;
        if (s_test.elapsed_us > limit_us) {
            s_test.elapsed_us = limit_us;
        }
        for (i = 0U; i < 4U; i++) {
            s_test.enc_total[i] += logical_delta[i];
        }
        if (s_test.request.action == CAL_ACTION_WHEEL) {
            s_test.distance_nano_mm +=
                odom.d_wheel_nano_mm[s_test.request.wheel];
        } else if (s_test.request.action == CAL_ACTION_STRAIGHT ||
                   s_test.request.action ==
                       CAL_ACTION_STRAIGHT_DISTANCE) {
            s_test.distance_nano_mm += odom.ds_nano_mm;
        }
        if (s_test.request.action == CAL_ACTION_TURN ||
            s_test.request.action == CAL_ACTION_TURN_ANGLE) {
            s_test.heading_delta_micro_mdeg += odom.dheading_micro_mdeg;
        }
        update_test_progress(&s_test);

        if (s_test.request.action == CAL_ACTION_RAW ||
            s_test.request.action == CAL_ACTION_WHEEL ||
            s_test.request.action == CAL_ACTION_STRAIGHT ||
            s_test.request.action == CAL_ACTION_TURN) {
            if (s_test.elapsed_us >= limit_us) {
                complete = true;
            }
        } else if (s_test.request.action ==
                   CAL_ACTION_STRAIGHT_DISTANCE) {
            int64_t target_nano =
                (int64_t)s_test.request.value * NANO_MM_PER_MM;
            if (s_test.distance_nano_mm >= target_nano) {
                complete = true;
            } else if (s_test.elapsed_us >= limit_us) {
                timeout = true;
            }
        } else if (s_test.request.action == CAL_ACTION_TURN_ANGLE) {
            int64_t target_micro =
                (int64_t)s_test.request.value * MICRO_MDEG_PER_MDEG;
            if ((s_test.request.value > 0 &&
                 s_test.heading_delta_micro_mdeg >= target_micro) ||
                (s_test.request.value < 0 &&
                 s_test.heading_delta_micro_mdeg <= target_micro)) {
                complete = true;
            } else if (s_test.elapsed_us >= limit_us) {
                timeout = true;
            }
        }

        if (complete) {
            int32_t verified = test_action_verified_mask(&s_test);
            uint8_t involved = test_involved_mask(&s_test);
            if (s_test.request.action == CAL_ACTION_RAW ||
                s_test.request.action == CAL_ACTION_WHEEL) {
                calibration_update_verified_mask((uint8_t)verified,
                                                 involved);
            } else if (verified == 0x0F) {
                calibration_update_verified_mask(0x0FU, 0x0FU);
            } else {
                calibration_update_verified_mask(0U, 0x0FU);
            }
            calibration_complete_test();
            s_test_active = false;
            outputs_allowed = false;
            stop_all_outputs();
        } else if (timeout) {
            calibration_update_verified_mask(0U,
                                             test_involved_mask(&s_test));
            calibration_fail_test(MOTION_FAULT_TEST_TIMEOUT, false);
            s_test_active = false;
            outputs_allowed = false;
            stop_all_outputs();
        }
        if (!s_test_active) {
            update_test_progress(&s_test);
        }
    }

    if (outputs_allowed) {
        calibration_state_t cal_for_targets = cal;
        if (s_test_active) {
            switch (s_test.request.action) {
                case CAL_ACTION_RAW:
                    if (s_test.request.wheel >= 0 &&
                        s_test.request.wheel < 4) {
                        raw_logical[s_test.request.wheel] =
                            s_test.request.value;
                    }
                    break;
                case CAL_ACTION_WHEEL:
                    if (s_test.request.wheel >= 0 &&
                        s_test.request.wheel < 4) {
                        targets_milli[s_test.request.wheel] =
                            s_test.request.value * 1000;
                    }
                    break;
                case CAL_ACTION_STRAIGHT:
                    fill_straight_targets(&cal_for_targets,
                                          s_test.request.value,
                                          heading_micro_to_mdeg(
                                              s_test.start_heading_micro_mdeg),
                                          heading_before_mdeg, targets_milli);
                    break;
                case CAL_ACTION_STRAIGHT_DISTANCE:
                    fill_straight_targets(&cal_for_targets,
                                          s_test.request.speed_mm_s,
                                          heading_micro_to_mdeg(
                                              s_test.start_heading_micro_mdeg),
                                          heading_before_mdeg, targets_milli);
                    break;
                case CAL_ACTION_TURN:
                    fill_turn_targets(&cal_for_targets,
                                      s_test.request.value, targets_milli);
                    break;
                case CAL_ACTION_TURN_ANGLE:
                    fill_turn_targets(
                        &cal_for_targets,
                        (s_test.request.value >= 0 ? 1 : -1) *
                            s_test.request.speed_mm_s,
                        targets_milli);
                    break;
                default:
                    break;
            }
        } else if (cmd_mode == MOTION_MODE_STRAIGHT) {
            fill_straight_targets(&cal_for_targets, cmd_speed, cmd_heading,
                                  heading_before_mdeg, targets_milli);
        } else if (cmd_mode == MOTION_MODE_TURN) {
            fill_turn_targets(&cal_for_targets, cmd_turn_rate, targets_milli);
        }
    }

    {
        uint8_t request_nonzero[4] = {0U, 0U, 0U, 0U};
        bool no_count_fault = false;

        for (i = 0U; i < 4U; i++) {
            int64_t deadzone_milli =
                (int64_t)cal.speed_deadzone_mm_s[i] * 1000LL;
            if (raw_logical[i] != 0) {
                request_nonzero[i] = 1U;
            } else if (targets_milli[i] != 0 &&
                       (int64_t)(targets_milli[i] < 0 ? -targets_milli[i]
                                                     : targets_milli[i]) >=
                           deadzone_milli) {
                request_nonzero[i] = 1U;
            } else {
                targets_milli[i] = 0;
                request_nonzero[i] = 0U;
            }
            s_wheel_rt[i].nonzero_request = request_nonzero[i];
            if (request_nonzero[i] != 0U) {
                if (logical_delta[i] == 0) {
                    uint64_t next = (uint64_t)s_wheel_rt[i].nonzero_request_us +
                                    dt_us;
                    s_wheel_rt[i].nonzero_request_us =
                        (next > 0xFFFFFFFFULL) ? 0xFFFFFFFFU
                                               : (uint32_t)next;
                } else {
                    s_wheel_rt[i].nonzero_request_us = 0U;
                }
            } else {
                s_wheel_rt[i].nonzero_request_us = 0U;
            }
            if (s_wheel_rt[i].nonzero_request_us >=
                (uint32_t)MOTION_WHEEL_NO_COUNT_MS * 1000U) {
                no_count_fault = true;
                fault_mask |= (uint32_t)(1U << i);
                s_wheel_rt[i].no_count = 1U;
            } else {
                s_wheel_rt[i].no_count = 0U;
            }
        }

        if (no_count_fault) {
            latch_fault_and_stop(MOTION_FAULT_WHEEL_NO_COUNT, s_test_active);
            s_fault_wheel_mask = fault_mask;
            clear_wheel_output_state();
            publish_wheel_state(logical_delta, target_mm_s, speed_mm_s,
                                logical_pulse, cal.motor_sign, cal.wheel_map,
                                (uint8_t)fault_mask);
            return motion_now_ms();
        }
    }

    if (!outputs_allowed) {
        publish_wheel_state(logical_delta, target_mm_s, speed_mm_s,
                            logical_pulse, cal.motor_sign, cal.wheel_map, 0U);
        return motion_now_ms();
    }

    for (i = 0U; i < 4U; i++) {
        int64_t target_q12;
        int64_t error_q12;
        int64_t integral;
        int64_t max_integral;
        int64_t u_q12;
        int64_t u_pulse;
        int64_t effort;
        int64_t magnitude;
        int32_t pwm_start;
        int32_t pwm_max;
        int32_t target_milli = targets_milli[i];

        target_mm_s[i] = round_div_i64((int64_t)target_milli, 1000LL);
        if (raw_logical[i] != 0) {
            int32_t pulse = clamp_i32(raw_logical[i],
                                      -(int32_t)cal.pwm_max,
                                      (int32_t)cal.pwm_max);
            logical_pulse[i] = pulse;
            s_wheel_rt[i].logical_pulse = pulse;
            s_wheel_rt[i].physical_pulse =
                pulse * (int32_t)cal.motor_sign[i];
            s_wheel_rt[i].integral_q12 = 0;
            continue;
        }
        if (target_milli == 0) {
            s_wheel_rt[i].integral_q12 = 0;
            s_wheel_rt[i].logical_pulse = 0;
            s_wheel_rt[i].physical_pulse = 0;
            logical_pulse[i] = 0;
            continue;
        }
        target_q12 = ((int64_t)target_milli * 4096LL +
                      (target_milli >= 0 ? 500LL : -500LL)) / 1000LL;
        error_q12 = target_q12 - (int64_t)feedback_q12[i];
        integral = s_wheel_rt[i].integral_q12;
        if ((int64_t)s_wheel_rt[i].logical_pulse * target_milli < 0) {
            integral = 0;
        }
        max_integral = (int64_t)cal.pwm_max * 4096LL * MOTION_KI_DIV;
        if (max_integral > 0) {
            integral += (error_q12 * (int64_t)dt_us) / 1000LL;
            if (integral > max_integral) {
                integral = max_integral;
            } else if (integral < -max_integral) {
                integral = -max_integral;
            }
        }
        s_wheel_rt[i].integral_q12 = integral;
        u_q12 = (int64_t)MOTION_KP_PULSE_PER_MM_S * error_q12 +
                integral / MOTION_KI_DIV;
        if (u_q12 >= 0) {
            u_pulse = (u_q12 + 2048LL) / 4096LL;
        } else {
            u_pulse = (u_q12 - 2048LL) / 4096LL;
        }
        effort = (target_milli >= 0) ? u_pulse : -u_pulse;
        pwm_start = (int32_t)cal.pwm_start[i];
        pwm_max = (int32_t)cal.pwm_max;
        if (pwm_start > pwm_max) {
            pwm_start = pwm_max;
        }
        magnitude = (int64_t)pwm_start + effort;
        if (magnitude < (int64_t)pwm_start) {
            magnitude = pwm_start;
        }
        /* Raise the floor only while this wheel has no edges. The first
         * edge drops the floor, and the 500 ms watchdog remains in force. */
        uint32_t quiet_us = s_wheel_rt[i].nonzero_request_us;
        if (quiet_us > MOTION_ASSIST_DELAY_US && pwm_start < MOTION_ASSIST_PWM &&
            target_milli > -100000 && target_milli < 100000) {
            uint32_t ramp_us = quiet_us - MOTION_ASSIST_DELAY_US;
            if (ramp_us > MOTION_ASSIST_RAMP_US) {
                ramp_us = MOTION_ASSIST_RAMP_US;
            }
            int32_t floor_pwm = pwm_start + (int32_t)(
                (uint32_t)(MOTION_ASSIST_PWM - pwm_start) * ramp_us / MOTION_ASSIST_RAMP_US);
            if (magnitude < floor_pwm) {
                magnitude = floor_pwm;
            }
        }
        if (magnitude > (int64_t)pwm_max) {
            magnitude = pwm_max;
        }
        logical_pulse[i] = (target_milli >= 0) ? (int32_t)magnitude
                                               : -(int32_t)magnitude;
        s_wheel_rt[i].logical_pulse = logical_pulse[i];
        s_wheel_rt[i].physical_pulse =
            logical_pulse[i] * (int32_t)cal.motor_sign[i];
    }

    wheel_map_apply_motor(cal.wheel_map, cal.motor_sign, logical_pulse);
    publish_wheel_state(logical_delta, target_mm_s, speed_mm_s,
                        logical_pulse, cal.motor_sign, cal.wheel_map, 0U);
    return motion_now_ms();
}
