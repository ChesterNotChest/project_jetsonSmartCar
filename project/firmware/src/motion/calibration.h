/*
 * route_car RAM calibration model and CALIBRATE action core (change 02).
 *
 * The state structure is fixed-layout and pointer-free so the platform/Flash
 * integration can export/import it directly.  Runtime wheels are logical
 * FL/FR/RL/RR (0..3); wheel_map maps each logical wheel to physical M1..M4.
 */
#ifndef ROUTE_CAR_MOTION_CALIBRATION_H
#define ROUTE_CAR_MOTION_CALIBRATION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CALIBRATION_WHEEL_COUNT 4U
#define CALIBRATION_ACTION_NAME_MAX 24U
#define CALIBRATION_ERROR_NAME_MAX 24U
#define CALIBRATION_PAYLOAD_MAX 224U
#define CALIBRATION_BLOB_MAX_BYTES 256U
#define CALIBRATION_BLOB_MAGIC 0x314C4143UL /* "CAL1" little-endian */
#define CALIBRATION_BLOB_FORMAT_VERSION 1U

typedef enum {
    CAL_WHEEL_FL = 0,
    CAL_WHEEL_FR = 1,
    CAL_WHEEL_RL = 2,
    CAL_WHEEL_RR = 3,
} calibration_wheel_t;

typedef enum {
    MOTION_FAULT_NONE = 0,
    MOTION_FAULT_WHEEL_NO_COUNT = 1,
    MOTION_FAULT_CONTROL_OVERRUN = 2,
    MOTION_FAULT_STOPPED = 3,
    MOTION_FAULT_TEST_TIMEOUT = 4,
} motion_fault_t;

typedef enum {
    CAL_TEST_STATE_IDLE = 0,
    CAL_TEST_STATE_RUNNING = 1,
    CAL_TEST_STATE_COMPLETED = 2,
    CAL_TEST_STATE_ABORTED = 3,
    CAL_TEST_STATE_FAULT = 4,
} calibration_test_state_t;

typedef enum {
    CAL_TEST_ACTION_NONE = 0,
    CAL_TEST_ACTION_RAW = 1,
    CAL_TEST_ACTION_WHEEL = 2,
    CAL_TEST_ACTION_STRAIGHT = 3,
    CAL_TEST_ACTION_TURN = 4,
    CAL_TEST_ACTION_STRAIGHT_DISTANCE = 5,
    CAL_TEST_ACTION_TURN_ANGLE = 6,
} calibration_test_action_t;

typedef enum {
    CAL_ACTION_NONE = 0,
    CAL_ACTION_RESET = 1,
    CAL_ACTION_SET_VERSION = 2,
    CAL_ACTION_SET_MAP = 3,
    CAL_ACTION_SET_SIGNS = 4,
    CAL_ACTION_SET_WHEEL = 5,
    CAL_ACTION_SET_TURN = 6,
    CAL_ACTION_SET_LIMITS = 7,
    CAL_ACTION_GET = 8,
    CAL_ACTION_CHECK = 9,
    CAL_ACTION_RAW = 10,
    CAL_ACTION_WHEEL = 11,
    CAL_ACTION_STRAIGHT = 12,
    CAL_ACTION_TURN = 13,
    CAL_ACTION_STRAIGHT_DISTANCE = 14,
    CAL_ACTION_TURN_ANGLE = 15,
    CAL_ACTION_STOP = 16,
    CAL_ACTION_CLEAR_FAULT = 17,
} calibration_action_t;

typedef enum {
    CAL_GET_STATUS = 0,
    CAL_GET_MAP = 1,
    CAL_GET_SIGNS = 2,
    CAL_GET_WHEEL = 3,
    CAL_GET_TURN = 4,
    CAL_GET_LIMITS = 5,
    CAL_GET_TEST = 6,
} calibration_get_section_t;

/* Fixed layout of the most recent calibration motion test (GET TEST). */
typedef struct {
    uint8_t state;       /* calibration_test_state_t */
    uint8_t action;      /* calibration_test_action_t */
    uint8_t fault;       /* motion_fault_t */
    int8_t reserved0;
    int32_t wheel;       /* 0..3 for RAW/WHEEL, -1 otherwise */
    uint32_t duration_ms;/* requested duration or derived timeout */
    uint32_t elapsed_ms;
    int32_t enc[CALIBRATION_WHEEL_COUNT]; /* logical, encoder_sign applied */
    int32_t distance_mm;
    int32_t heading_delta_mdeg;
} calibration_test_record_t;

/*
 * Complete calibration structure (parameters + runtime evidence).
 * Defaults after calibration_init()/RESET:
 *   version=0, wheel_map=1..4, signs=+1, counts_per_m=5000,
 *   pwm_start=200, pwm_deadzone=0, speed_deadzone_mm_s=0,
 *   forward_scale_permille=1000, turn_effective_track_mm=680,
 *   turn_scale_permille=1000, max_speed_mm_s=200, pwm_max=4000,
 *   complete=0, verified_mask=0, calibrated=0, fault=NONE, test=IDLE.
 */
typedef struct {
    uint32_t version;
    uint8_t wheel_map[CALIBRATION_WHEEL_COUNT];
    int8_t encoder_sign[CALIBRATION_WHEEL_COUNT];
    int8_t motor_sign[CALIBRATION_WHEEL_COUNT];
    uint32_t counts_per_m[CALIBRATION_WHEEL_COUNT];
    uint16_t pwm_start[CALIBRATION_WHEEL_COUNT];
    uint16_t pwm_deadzone[CALIBRATION_WHEEL_COUNT];
    uint16_t speed_deadzone_mm_s[CALIBRATION_WHEEL_COUNT];
    uint16_t forward_scale_permille;
    uint16_t turn_effective_track_mm;
    uint16_t turn_scale_permille;
    uint16_t max_speed_mm_s;
    uint16_t pwm_max;
    uint8_t complete;
    uint8_t verified_mask;
    uint8_t calibrated;
    uint8_t fault;       /* motion_fault_t; latched calibration fault */
    uint32_t reserved0;
    calibration_test_record_t test;
} calibration_state_t;

/* Request handed by the action core to the motion thread test state machine. */
typedef struct {
    calibration_action_t action;
    int32_t wheel;        /* -1 for multi-wheel actions */
    int32_t value;        /* pulse/speed/turn_rate/distance/angle_mdeg */
    int32_t speed_mm_s;   /* STRAIGHT_DISTANCE speed or TURN_ANGLE rate */
    uint32_t duration_ms; /* bench duration or derived closed-loop timeout */
} calibration_motion_request_t;

/*
 * Motion-thread backend. calibration_init() resets only calibration state and
 * leaves any registered backend intact; motion_control_init() registers the
 * real backend after calibration_init(). start() must be atomic and return
 * 0 (accepted), 1 (BUSY) or 2 (FAULT); stop() is an atomic request that the
 * next motion cycle applies.
 */
typedef struct {
    int (*start)(const calibration_motion_request_t *request);
    void (*stop)(void);
} calibration_motion_backend_t;

/* Result of one CALIBRATE action. On success payload is the exact field list
 * after the action name, joined by '|' (no leading/trailing '|'). */
typedef struct {
    bool ok;
    calibration_action_t action;
    char action_name[CALIBRATION_ACTION_NAME_MAX];
    char error_code[CALIBRATION_ERROR_NAME_MAX];
    char payload[CALIBRATION_PAYLOAD_MAX];
} calibration_result_t;

/* Model lifecycle and snapshots. */
void calibration_init(void);
void calibration_get_state(calibration_state_t *out);
bool calibration_params_valid(const calibration_state_t *state);
void calibration_get_test_record(calibration_test_record_t *out);
bool calibration_test_is_active(void);
const char *calibration_fault_name(uint8_t fault);
const char *calibration_test_state_name(uint8_t state);
const char *calibration_test_action_name(uint8_t action);

/*
 * Export/import API for platform Flash persistence. export_state/get_state
 * copy the complete fixed-layout structure. import_state validates all
 * ranges/permutations, clears a RUNNING test to IDLE and preserves a latched
 * WHEEL_NO_COUNT/CONTROL_OVERRUN only when calibrated is cleared. export_blob
 * writes a portable little-endian blob:
 *   u32 magic, u16 format_version, u16 payload_len,
 *   payload (all state fields, little-endian), u32 crc32(payload)
 * import_blob verifies magic/length/CRC/state and applies it atomically.
 */
int calibration_export_state(calibration_state_t *out);
int calibration_import_state(const calibration_state_t *state);
size_t calibration_blob_size(void);
int calibration_export_blob(uint8_t *buf, size_t capacity, size_t *out_len);
int calibration_import_blob(const uint8_t *buf, size_t len);

/*
 * Action core used by serial/calibrate_service and calibration_diag.
 * args are the fields after the action name (for GET: section[,wheel]).
 * Returns 0 on success (result->ok=true) or -1 on error (result->ok=false,
 * result->error_code = BAD_ACTION/BAD_FRAME/RANGE/INCOMPLETE/BUSY/FAULT).
 */
int calibration_command(const char *action_name,
                        const char *const *args, uint32_t arg_count,
                        calibration_result_t *result);

/* Helpers for motion_control/calibration_diag. */
int calibration_set_motion_backend(const calibration_motion_backend_t *backend);
void calibration_set_test_running(const calibration_motion_request_t *request);
void calibration_set_test_progress(int32_t enc[CALIBRATION_WHEEL_COUNT],
                                   int32_t distance_mm,
                                   int32_t heading_delta_mdeg,
                                   uint32_t elapsed_ms);
void calibration_complete_test(void);
void calibration_abort_test(motion_fault_t test_fault);
void calibration_fail_test(motion_fault_t test_fault, bool latch_fault);
void calibration_set_fault(motion_fault_t fault);
void calibration_update_verified_mask(uint8_t mask, uint8_t clear_mask);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_MOTION_CALIBRATION_H */
