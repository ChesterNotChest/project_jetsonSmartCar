/*
 * route_car RAM calibration model, validation, CALIBRATE action core and
 * portable Flash blob import/export (change 02).
 */
#include "calibration.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "los_interrupt.h"

#define CAL_DEFAULT_COUNTS_PER_M 5000U
#define CAL_DEFAULT_PWM_START 200U
#define CAL_DEFAULT_PWM_DEADZONE 0U
#define CAL_DEFAULT_SPEED_DEADZONE 0U
#define CAL_DEFAULT_FORWARD_SCALE 1000U
#define CAL_DEFAULT_TURN_TRACK 200U
#define CAL_DEFAULT_TURN_SCALE 1000U
#define CAL_DEFAULT_MAX_SPEED 200U
#define CAL_DEFAULT_PWM_MAX 4000U

#define CAL_SECTION_VERSION (1UL << 0)
#define CAL_SECTION_MAP (1UL << 1)
#define CAL_SECTION_SIGNS (1UL << 2)
#define CAL_SECTION_WHEEL_BASE 3U
#define CAL_SECTION_WHEEL(w) (1UL << (CAL_SECTION_WHEEL_BASE + (w)))
#define CAL_SECTION_TURN (1UL << 7)
#define CAL_SECTION_LIMITS (1UL << 8)
#define CAL_SECTION_ALL 0x1FFUL

typedef struct {
    const char *name;
    calibration_action_t action;
} action_name_entry_t;

static const action_name_entry_t s_actions[] = {
    {"RESET", CAL_ACTION_RESET},
    {"SET_VERSION", CAL_ACTION_SET_VERSION},
    {"SET_MAP", CAL_ACTION_SET_MAP},
    {"SET_SIGNS", CAL_ACTION_SET_SIGNS},
    {"SET_WHEEL", CAL_ACTION_SET_WHEEL},
    {"SET_TURN", CAL_ACTION_SET_TURN},
    {"SET_LIMITS", CAL_ACTION_SET_LIMITS},
    {"GET", CAL_ACTION_GET},
    {"CHECK", CAL_ACTION_CHECK},
    {"RAW", CAL_ACTION_RAW},
    {"WHEEL", CAL_ACTION_WHEEL},
    {"STRAIGHT", CAL_ACTION_STRAIGHT},
    {"TURN", CAL_ACTION_TURN},
    {"STRAIGHT_DISTANCE", CAL_ACTION_STRAIGHT_DISTANCE},
    {"TURN_ANGLE", CAL_ACTION_TURN_ANGLE},
    {"STOP", CAL_ACTION_STOP},
    {"CLEAR_FAULT", CAL_ACTION_CLEAR_FAULT},
};

static calibration_state_t s_state;
static uint32_t s_sections_set;
static calibration_motion_backend_t s_backend;

static uint32_t cal_lock(void)
{
    return LOS_IntLock();
}

static void cal_unlock(uint32_t state)
{
    LOS_IntRestore(state);
}

static void default_state(calibration_state_t *state)
{
    uint8_t i;

    memset(state, 0, sizeof(*state));
    state->version = 0U;
    for (i = 0U; i < CALIBRATION_WHEEL_COUNT; i++) {
        state->wheel_map[i] = (uint8_t)(i + 1U);
        state->encoder_sign[i] = 1;
        state->motor_sign[i] = 1;
        state->counts_per_m[i] = CAL_DEFAULT_COUNTS_PER_M;
        state->pwm_start[i] = CAL_DEFAULT_PWM_START;
        state->pwm_deadzone[i] = CAL_DEFAULT_PWM_DEADZONE;
        state->speed_deadzone_mm_s[i] = CAL_DEFAULT_SPEED_DEADZONE;
    }
    state->forward_scale_permille = CAL_DEFAULT_FORWARD_SCALE;
    state->turn_effective_track_mm = CAL_DEFAULT_TURN_TRACK;
    state->turn_scale_permille = CAL_DEFAULT_TURN_SCALE;
    state->max_speed_mm_s = CAL_DEFAULT_MAX_SPEED;
    state->pwm_max = CAL_DEFAULT_PWM_MAX;
    state->complete = 0U;
    state->verified_mask = 0U;
    state->calibrated = 0U;
    state->fault = (uint8_t)MOTION_FAULT_NONE;
    state->test.state = (uint8_t)CAL_TEST_STATE_IDLE;
    state->test.action = (uint8_t)CAL_TEST_ACTION_NONE;
    state->test.fault = (uint8_t)MOTION_FAULT_NONE;
    state->test.wheel = -1;
}

static bool map_valid(const uint8_t wheel_map[4])
{
    uint8_t seen = 0U;
    uint8_t i;

    for (i = 0U; i < CALIBRATION_WHEEL_COUNT; i++) {
        uint8_t channel = wheel_map[i];
        if (channel < 1U || channel > 4U) {
            return false;
        }
        if ((seen & (uint8_t)(1U << (channel - 1U))) != 0U) {
            return false;
        }
        seen |= (uint8_t)(1U << (channel - 1U));
    }
    return seen == 0x0FU;
}

static bool signs_valid(const int8_t signs[4])
{
    uint8_t i;

    for (i = 0U; i < CALIBRATION_WHEEL_COUNT; i++) {
        if (signs[i] != 1 && signs[i] != -1) {
            return false;
        }
    }
    return true;
}

static bool ranges_valid(const calibration_state_t *state)
{
    uint8_t i;
    uint16_t max_pwm_start = 0U;

    if (!map_valid(state->wheel_map) ||
        !signs_valid(state->encoder_sign) ||
        !signs_valid(state->motor_sign)) {
        return false;
    }
    for (i = 0U; i < CALIBRATION_WHEEL_COUNT; i++) {
        if (state->counts_per_m[i] < 100U ||
            state->counts_per_m[i] > 200000U) {
            return false;
        }
        if (state->pwm_start[i] < 200U || state->pwm_start[i] > 4000U) {
            return false;
        }
        if (state->pwm_deadzone[i] > state->pwm_start[i]) {
            return false;
        }
        if (state->speed_deadzone_mm_s[i] > 50U) {
            return false;
        }
        if (state->pwm_start[i] > max_pwm_start) {
            max_pwm_start = state->pwm_start[i];
        }
    }
    if (state->forward_scale_permille < 800U ||
        state->forward_scale_permille > 1200U) {
        return false;
    }
    if (state->turn_effective_track_mm < 50U ||
        state->turn_effective_track_mm > 1000U) {
        return false;
    }
    if (state->turn_scale_permille < 500U ||
        state->turn_scale_permille > 1500U) {
        return false;
    }
    if (state->max_speed_mm_s < 50U || state->max_speed_mm_s > 200U) {
        return false;
    }
    if (state->pwm_max < 200U || state->pwm_max > 4000U) {
        return false;
    }
    if (state->pwm_max < max_pwm_start) {
        return false;
    }
    return true;
}

bool calibration_params_valid(const calibration_state_t *state)
{
    if (state == NULL || !ranges_valid(state)) {
        return false;
    }
    return state->version >= 1U;
}

static bool test_record_valid(const calibration_state_t *state)
{
    const calibration_test_record_t *test = &state->test;

    if (test->state > (uint8_t)CAL_TEST_STATE_FAULT ||
        test->action > (uint8_t)CAL_TEST_ACTION_TURN_ANGLE ||
        test->fault > (uint8_t)MOTION_FAULT_TEST_TIMEOUT ||
        test->wheel < -1 || test->wheel > 3) {
        return false;
    }
    return true;
}

static bool state_valid_for_import(const calibration_state_t *state)
{
    if (state == NULL) {
        return false;
    }
    if (!ranges_valid(state) || !test_record_valid(state)) {
        return false;
    }
    if (state->complete > 1U || state->calibrated > 1U ||
        state->verified_mask > 0x0FU) {
        return false;
    }
    if (state->fault > (uint8_t)MOTION_FAULT_CONTROL_OVERRUN) {
        return false;
    }
    if (state->complete != 0U) {
        if (state->version < 1U) {
            return false;
        }
    }
    if (state->calibrated != 0U) {
        if (state->complete == 0U ||
            state->fault != (uint8_t)MOTION_FAULT_NONE) {
            return false;
        }
    }
    if (state->fault != (uint8_t)MOTION_FAULT_NONE &&
        state->calibrated != 0U) {
        return false;
    }
    return true;
}

static void recompute_complete_locked(void)
{
    bool all_sections = ((s_sections_set & CAL_SECTION_ALL) == CAL_SECTION_ALL);
    s_state.complete = (all_sections && calibration_params_valid(&s_state)) ? 1U : 0U;
}

static void clear_verification_locked(void)
{
    s_state.verified_mask = 0U;
    s_state.calibrated = 0U;
}

void calibration_init(void)
{
    uint32_t lock = cal_lock();
    default_state(&s_state);
    s_sections_set = 0U;
    cal_unlock(lock);
}

void calibration_get_state(calibration_state_t *out)
{
    uint32_t lock;

    if (out == NULL) {
        return;
    }
    lock = cal_lock();
    *out = s_state;
    cal_unlock(lock);
}

void calibration_get_test_record(calibration_test_record_t *out)
{
    uint32_t lock;

    if (out == NULL) {
        return;
    }
    lock = cal_lock();
    *out = s_state.test;
    cal_unlock(lock);
}

bool calibration_test_is_active(void)
{
    bool active;
    uint32_t lock = cal_lock();

    active = (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING);
    cal_unlock(lock);
    return active;
}

const char *calibration_fault_name(uint8_t fault)
{
    switch (fault) {
        case MOTION_FAULT_NONE:
            return "NONE";
        case MOTION_FAULT_WHEEL_NO_COUNT:
            return "WHEEL_NO_COUNT";
        case MOTION_FAULT_CONTROL_OVERRUN:
            return "CONTROL_OVERRUN";
        case MOTION_FAULT_STOPPED:
            return "STOPPED";
        case MOTION_FAULT_TEST_TIMEOUT:
            return "TEST_TIMEOUT";
        default:
            return "NONE";
    }
}

const char *calibration_test_state_name(uint8_t state)
{
    switch (state) {
        case CAL_TEST_STATE_IDLE:
            return "IDLE";
        case CAL_TEST_STATE_RUNNING:
            return "RUNNING";
        case CAL_TEST_STATE_COMPLETED:
            return "COMPLETED";
        case CAL_TEST_STATE_ABORTED:
            return "ABORTED";
        case CAL_TEST_STATE_FAULT:
            return "FAULT";
        default:
            return "IDLE";
    }
}

const char *calibration_test_action_name(uint8_t action)
{
    switch (action) {
        case CAL_TEST_ACTION_NONE:
            return "NONE";
        case CAL_TEST_ACTION_RAW:
            return "RAW";
        case CAL_TEST_ACTION_WHEEL:
            return "WHEEL";
        case CAL_TEST_ACTION_STRAIGHT:
            return "STRAIGHT";
        case CAL_TEST_ACTION_TURN:
            return "TURN";
        case CAL_TEST_ACTION_STRAIGHT_DISTANCE:
            return "STRAIGHT_DISTANCE";
        case CAL_TEST_ACTION_TURN_ANGLE:
            return "TURN_ANGLE";
        default:
            return "NONE";
    }
}

int calibration_export_state(calibration_state_t *out)
{
    if (out == NULL) {
        return -1;
    }
    calibration_get_state(out);
    return 0;
}

int calibration_import_state(const calibration_state_t *state)
{
    calibration_state_t temp;
    uint32_t lock;

    if (!state_valid_for_import(state)) {
        return -1;
    }
    temp = *state;
    if (temp.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
        memset(&temp.test, 0, sizeof(temp.test));
        temp.test.state = (uint8_t)CAL_TEST_STATE_IDLE;
        temp.test.action = (uint8_t)CAL_TEST_ACTION_NONE;
        temp.test.fault = (uint8_t)MOTION_FAULT_NONE;
        temp.test.wheel = -1;
    }
    temp.reserved0 = 0U;
    lock = cal_lock();
    s_state = temp;
    s_sections_set = (temp.complete != 0U) ? CAL_SECTION_ALL : 0U;
    if (temp.complete != 0U && calibration_params_valid(&temp)) {
        s_sections_set = CAL_SECTION_ALL;
    }
    cal_unlock(lock);
    return 0;
}

int calibration_set_motion_backend(const calibration_motion_backend_t *backend)
{
    uint32_t lock = cal_lock();

    if (backend == NULL) {
        memset(&s_backend, 0, sizeof(s_backend));
    } else {
        s_backend = *backend;
    }
    cal_unlock(lock);
    return 0;
}

static void write_u16_le(uint8_t *buf, size_t *offset, uint16_t value)
{
    buf[(*offset)++] = (uint8_t)(value & 0xFFU);
    buf[(*offset)++] = (uint8_t)((value >> 8) & 0xFFU);
}

static void write_u32_le(uint8_t *buf, size_t *offset, uint32_t value)
{
    buf[(*offset)++] = (uint8_t)(value & 0xFFU);
    buf[(*offset)++] = (uint8_t)((value >> 8) & 0xFFU);
    buf[(*offset)++] = (uint8_t)((value >> 16) & 0xFFU);
    buf[(*offset)++] = (uint8_t)((value >> 24) & 0xFFU);
}

static uint16_t read_u16_le(const uint8_t *buf, size_t *offset)
{
    uint16_t value = (uint16_t)buf[*offset];
    value |= (uint16_t)((uint16_t)buf[*offset + 1U] << 8);
    *offset += 2U;
    return value;
}

static uint32_t read_u32_le(const uint8_t *buf, size_t *offset)
{
    uint32_t value = (uint32_t)buf[*offset];
    value |= (uint32_t)buf[*offset + 1U] << 8;
    value |= (uint32_t)buf[*offset + 2U] << 16;
    value |= (uint32_t)buf[*offset + 3U] << 24;
    *offset += 4U;
    return value;
}

static uint32_t crc32_bytes(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFUL;
    size_t i;
    uint8_t bit;

    for (i = 0U; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (bit = 0U; bit < 8U; bit++) {
            if ((crc & 1UL) != 0UL) {
                crc = (crc >> 1) ^ 0xEDB88320UL;
            } else {
                crc >>= 1;
            }
        }
    }
    return ~crc;
}

static size_t pack_state_payload(const calibration_state_t *state, uint8_t *buf)
{
    size_t offset = 0U;
    uint8_t i;

    write_u32_le(buf, &offset, state->version);
    for (i = 0U; i < 4U; i++) {
        buf[offset++] = state->wheel_map[i];
    }
    for (i = 0U; i < 4U; i++) {
        buf[offset++] = (uint8_t)state->encoder_sign[i];
    }
    for (i = 0U; i < 4U; i++) {
        buf[offset++] = (uint8_t)state->motor_sign[i];
    }
    for (i = 0U; i < 4U; i++) {
        write_u32_le(buf, &offset, state->counts_per_m[i]);
    }
    for (i = 0U; i < 4U; i++) {
        write_u16_le(buf, &offset, state->pwm_start[i]);
    }
    for (i = 0U; i < 4U; i++) {
        write_u16_le(buf, &offset, state->pwm_deadzone[i]);
    }
    for (i = 0U; i < 4U; i++) {
        write_u16_le(buf, &offset, state->speed_deadzone_mm_s[i]);
    }
    write_u16_le(buf, &offset, state->forward_scale_permille);
    write_u16_le(buf, &offset, state->turn_effective_track_mm);
    write_u16_le(buf, &offset, state->turn_scale_permille);
    write_u16_le(buf, &offset, state->max_speed_mm_s);
    write_u16_le(buf, &offset, state->pwm_max);
    buf[offset++] = state->complete;
    buf[offset++] = state->verified_mask;
    buf[offset++] = state->calibrated;
    buf[offset++] = state->fault;
    write_u32_le(buf, &offset, 0U);
    buf[offset++] = state->test.state;
    buf[offset++] = state->test.action;
    buf[offset++] = state->test.fault;
    buf[offset++] = (uint8_t)state->test.reserved0;
    write_u32_le(buf, &offset, (uint32_t)state->test.wheel);
    write_u32_le(buf, &offset, state->test.duration_ms);
    write_u32_le(buf, &offset, state->test.elapsed_ms);
    for (i = 0U; i < 4U; i++) {
        write_u32_le(buf, &offset, (uint32_t)state->test.enc[i]);
    }
    write_u32_le(buf, &offset, (uint32_t)state->test.distance_mm);
    write_u32_le(buf, &offset, (uint32_t)state->test.heading_delta_mdeg);
    return offset;
}

static bool unpack_state_payload(const uint8_t *buf, size_t len,
                                 calibration_state_t *state)
{
    size_t offset = 0U;
    uint8_t i;

    if (len != 114U) {
        return false;
    }
    memset(state, 0, sizeof(*state));
    state->version = read_u32_le(buf, &offset);
    for (i = 0U; i < 4U; i++) {
        state->wheel_map[i] = buf[offset++];
    }
    for (i = 0U; i < 4U; i++) {
        state->encoder_sign[i] = (int8_t)buf[offset++];
    }
    for (i = 0U; i < 4U; i++) {
        state->motor_sign[i] = (int8_t)buf[offset++];
    }
    for (i = 0U; i < 4U; i++) {
        state->counts_per_m[i] = read_u32_le(buf, &offset);
    }
    for (i = 0U; i < 4U; i++) {
        state->pwm_start[i] = read_u16_le(buf, &offset);
    }
    for (i = 0U; i < 4U; i++) {
        state->pwm_deadzone[i] = read_u16_le(buf, &offset);
    }
    for (i = 0U; i < 4U; i++) {
        state->speed_deadzone_mm_s[i] = read_u16_le(buf, &offset);
    }
    state->forward_scale_permille = read_u16_le(buf, &offset);
    state->turn_effective_track_mm = read_u16_le(buf, &offset);
    state->turn_scale_permille = read_u16_le(buf, &offset);
    state->max_speed_mm_s = read_u16_le(buf, &offset);
    state->pwm_max = read_u16_le(buf, &offset);
    state->complete = buf[offset++];
    state->verified_mask = buf[offset++];
    state->calibrated = buf[offset++];
    state->fault = buf[offset++];
    state->reserved0 = read_u32_le(buf, &offset);
    state->test.state = buf[offset++];
    state->test.action = buf[offset++];
    state->test.fault = buf[offset++];
    state->test.reserved0 = (int8_t)buf[offset++];
    state->test.wheel = (int32_t)read_u32_le(buf, &offset);
    state->test.duration_ms = read_u32_le(buf, &offset);
    state->test.elapsed_ms = read_u32_le(buf, &offset);
    for (i = 0U; i < 4U; i++) {
        state->test.enc[i] = (int32_t)read_u32_le(buf, &offset);
    }
    state->test.distance_mm = (int32_t)read_u32_le(buf, &offset);
    state->test.heading_delta_mdeg = (int32_t)read_u32_le(buf, &offset);
    return offset == len;
}

size_t calibration_blob_size(void)
{
    return 8U + 114U + 4U;
}

int calibration_export_blob(uint8_t *buf, size_t capacity, size_t *out_len)
{
    calibration_state_t state;
    size_t offset = 0U;
    size_t payload_len;
    uint32_t crc;

    if (buf == NULL || out_len == NULL || capacity < calibration_blob_size()) {
        return -1;
    }
    calibration_get_state(&state);
    write_u32_le(buf, &offset, CALIBRATION_BLOB_MAGIC);
    write_u16_le(buf, &offset, (uint16_t)CALIBRATION_BLOB_FORMAT_VERSION);
    write_u16_le(buf, &offset, 114U);
    offset += pack_state_payload(&state, &buf[offset]);
    payload_len = offset - 8U;
    crc = crc32_bytes(&buf[8], payload_len);
    write_u32_le(buf, &offset, crc);
    *out_len = offset;
    return 0;
}

int calibration_import_blob(const uint8_t *buf, size_t len)
{
    uint32_t magic;
    uint16_t format_version;
    uint16_t payload_len;
    uint32_t crc_expected;
    uint32_t crc_actual;
    calibration_state_t state;
    size_t offset = 0U;
    size_t crc_offset;

    if (buf == NULL || len != calibration_blob_size()) {
        return -1;
    }
    magic = read_u32_le(buf, &offset);
    format_version = read_u16_le(buf, &offset);
    payload_len = read_u16_le(buf, &offset);
    if (magic != CALIBRATION_BLOB_MAGIC ||
        format_version != (uint16_t)CALIBRATION_BLOB_FORMAT_VERSION ||
        payload_len != 114U) {
        return -1;
    }
    crc_offset = 8U + (size_t)payload_len;
    crc_expected = read_u32_le(buf, &crc_offset);
    crc_actual = crc32_bytes(&buf[8], payload_len);
    if (crc_actual != crc_expected) {
        return -1;
    }
    if (!unpack_state_payload(&buf[8], payload_len, &state)) {
        return -1;
    }
    return calibration_import_state(&state);
}

static bool parse_i32(const char *str, int32_t *out)
{
    uint64_t value = 0U;
    bool negative = false;
    size_t i = 0U;

    if (str == NULL || str[0] == '\0' || out == NULL) {
        return false;
    }
    if (str[0] == '+' || str[0] == '-') {
        negative = (str[0] == '-');
        i = 1U;
        if (str[i] == '\0') {
            return false;
        }
    }
    for (; str[i] != '\0'; i++) {
        unsigned digit;
        if (str[i] < '0' || str[i] > '9') {
            return false;
        }
        digit = (unsigned)(str[i] - '0');
        value = value * 10U + digit;
        if (value > 4294967296ULL) {
            return false;
        }
    }
    if (negative) {
        if (value > 2147483648ULL) {
            return false;
        }
        *out = (value == 2147483648ULL) ? (-2147483647 - 1)
                                        : -(int32_t)value;
    } else {
        if (value > 2147483647ULL) {
            return false;
        }
        *out = (int32_t)value;
    }
    return true;
}

static bool parse_u32(const char *str, uint32_t *out)
{
    uint64_t value = 0U;
    size_t i = 0U;

    if (str == NULL || str[0] == '\0' || out == NULL) {
        return false;
    }
    for (; str[i] != '\0'; i++) {
        if (str[i] < '0' || str[i] > '9') {
            return false;
        }
        value = value * 10U + (uint64_t)(str[i] - '0');
        if (value > 4294967295ULL) {
            return false;
        }
    }
    *out = (uint32_t)value;
    return true;
}

static void result_init(calibration_result_t *result, const char *action_name)
{
    memset(result, 0, sizeof(*result));
    if (action_name != NULL) {
        (void)snprintf(result->action_name, sizeof(result->action_name), "%s",
                       action_name);
    }
}

static int result_error(calibration_result_t *result, const char *code)
{
    result->ok = false;
    (void)snprintf(result->error_code, sizeof(result->error_code), "%s", code);
    return -1;
}

static int result_ok(calibration_result_t *result, calibration_action_t action,
                     const char *fmt, ...)
{
    va_list args;
    int written;

    result->ok = true;
    result->action = action;
    va_start(args, fmt);
    written = vsnprintf(result->payload, sizeof(result->payload), fmt, args);
    va_end(args);
    if (written < 0 || (size_t)written >= sizeof(result->payload)) {
        result->ok = false;
        (void)snprintf(result->error_code, sizeof(result->error_code), "%s",
                       "BAD_FRAME");
        result->payload[0] = '\0';
        return -1;
    }
    return 0;
}

static calibration_action_t lookup_action(const char *name)
{
    size_t i;

    if (name == NULL) {
        return CAL_ACTION_NONE;
    }
    for (i = 0U; i < sizeof(s_actions) / sizeof(s_actions[0]); i++) {
        if (strcmp(name, s_actions[i].name) == 0) {
            return s_actions[i].action;
        }
    }
    return CAL_ACTION_NONE;
}

static calibration_test_action_t test_action_from_cal(calibration_action_t action)
{
    switch (action) {
        case CAL_ACTION_RAW:
            return CAL_TEST_ACTION_RAW;
        case CAL_ACTION_WHEEL:
            return CAL_TEST_ACTION_WHEEL;
        case CAL_ACTION_STRAIGHT:
            return CAL_TEST_ACTION_STRAIGHT;
        case CAL_ACTION_TURN:
            return CAL_TEST_ACTION_TURN;
        case CAL_ACTION_STRAIGHT_DISTANCE:
            return CAL_TEST_ACTION_STRAIGHT_DISTANCE;
        case CAL_ACTION_TURN_ANGLE:
            return CAL_TEST_ACTION_TURN_ANGLE;
        default:
            return CAL_TEST_ACTION_NONE;
    }
}

static uint32_t derived_timeout_ms(uint32_t value, uint32_t rate)
{
    uint64_t numerator;
    uint64_t theory_ms;
    uint64_t timeout;

    if (rate == 0U) {
        return 0U;
    }
    numerator = (uint64_t)value * 1000ULL;
    theory_ms = (numerator + (uint64_t)rate - 1ULL) / (uint64_t)rate;
    timeout = theory_ms * 3ULL;
    if (timeout < 3000ULL) {
        timeout = 3000ULL;
    }
    if (timeout > 0xFFFFFFFFULL) {
        timeout = 0xFFFFFFFFULL;
    }
    return (uint32_t)timeout;
}

static bool build_get_payload(const calibration_state_t *state,
                              calibration_get_section_t section,
                              int32_t wheel, char *payload, size_t size)
{
    int written = -1;

    switch (section) {
        case CAL_GET_STATUS:
            written = snprintf(payload, size, "STATUS|%lu|%u|%u|%u|%s",
                               (unsigned long)state->version,
                               (unsigned)state->complete,
                               (unsigned)state->calibrated,
                               (unsigned)state->verified_mask,
                               calibration_fault_name(state->fault));
            break;
        case CAL_GET_MAP:
            written = snprintf(payload, size, "MAP|%u|%u|%u|%u",
                               (unsigned)state->wheel_map[0],
                               (unsigned)state->wheel_map[1],
                               (unsigned)state->wheel_map[2],
                               (unsigned)state->wheel_map[3]);
            break;
        case CAL_GET_SIGNS:
            written = snprintf(payload, size, "SIGNS|%d|%d|%d|%d|%d|%d|%d|%d",
                               (int)state->encoder_sign[0],
                               (int)state->encoder_sign[1],
                               (int)state->encoder_sign[2],
                               (int)state->encoder_sign[3],
                               (int)state->motor_sign[0],
                               (int)state->motor_sign[1],
                               (int)state->motor_sign[2],
                               (int)state->motor_sign[3]);
            break;
        case CAL_GET_WHEEL:
            if (wheel < 0 || wheel > 3) {
                return false;
            }
            written = snprintf(payload, size, "WHEEL|%ld|%lu|%u|%u|%u",
                               (long)wheel,
                               (unsigned long)state->counts_per_m[wheel],
                               (unsigned)state->pwm_start[wheel],
                               (unsigned)state->pwm_deadzone[wheel],
                               (unsigned)state->speed_deadzone_mm_s[wheel]);
            break;
        case CAL_GET_TURN:
            written = snprintf(payload, size, "TURN|%u|%u|%u",
                               (unsigned)state->forward_scale_permille,
                               (unsigned)state->turn_effective_track_mm,
                               (unsigned)state->turn_scale_permille);
            break;
        case CAL_GET_LIMITS:
            written = snprintf(payload, size, "LIMITS|%u|%u",
                               (unsigned)state->max_speed_mm_s,
                               (unsigned)state->pwm_max);
            break;
        case CAL_GET_TEST:
            written = snprintf(payload, size,
                               "TEST|%s|%s|%ld|%lu|%lu|%ld|%ld|%ld|%ld|%ld|%ld|%s",
                               calibration_test_state_name(state->test.state),
                               calibration_test_action_name(state->test.action),
                               (long)state->test.wheel,
                               (unsigned long)state->test.duration_ms,
                               (unsigned long)state->test.elapsed_ms,
                               (long)state->test.enc[0],
                               (long)state->test.enc[1],
                               (long)state->test.enc[2],
                               (long)state->test.enc[3],
                               (long)state->test.distance_mm,
                               (long)state->test.heading_delta_mdeg,
                               calibration_fault_name(state->test.fault));
            break;
        default:
            return false;
    }
    return written >= 0 && (size_t)written < size;
}

static bool parse_get_section(const char *name, calibration_get_section_t *out)
{
    static const char *const names[] = {
        "STATUS", "MAP", "SIGNS", "WHEEL", "TURN", "LIMITS", "TEST"
    };
    uint32_t i;

    if (name == NULL || out == NULL) {
        return false;
    }
    for (i = 0U; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(name, names[i]) == 0) {
            *out = (calibration_get_section_t)i;
            return true;
        }
    }
    return false;
}

static int submit_test_request(calibration_action_t action,
                               const calibration_motion_request_t *request,
                               const char *payload,
                               calibration_result_t *result)
{
    calibration_test_record_t previous;
    int backend_result;
    uint32_t lock = cal_lock();

    if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
        cal_unlock(lock);
        return result_error(result, "BUSY");
    }
    if (s_state.complete == 0U || !calibration_params_valid(&s_state)) {
        cal_unlock(lock);
        return result_error(result, "INCOMPLETE");
    }
    if (s_state.fault != (uint8_t)MOTION_FAULT_NONE) {
        cal_unlock(lock);
        return result_error(result, "FAULT");
    }
    if (s_backend.start == NULL) {
        cal_unlock(lock);
        return result_error(result, "FAULT");
    }
    previous = s_state.test;
    memset(&s_state.test, 0, sizeof(s_state.test));
    s_state.test.state = (uint8_t)CAL_TEST_STATE_RUNNING;
    s_state.test.action = (uint8_t)test_action_from_cal(action);
    s_state.test.fault = (uint8_t)MOTION_FAULT_NONE;
    s_state.test.wheel = request->wheel;
    s_state.test.duration_ms = request->duration_ms;
    backend_result = s_backend.start(request);
    if (backend_result != 0) {
        s_state.test = previous;
        cal_unlock(lock);
        return result_error(result, backend_result == 1 ? "BUSY" : "FAULT");
    }
    cal_unlock(lock);
    return result_ok(result, action, "%s", payload);
}

int calibration_command(const char *action_name,
                        const char *const *args, uint32_t arg_count,
                        calibration_result_t *result)
{
    calibration_action_t action;
    calibration_state_t snapshot;
    char payload[CALIBRATION_PAYLOAD_MAX];
    uint32_t lock;

    if (result == NULL) {
        return -1;
    }
    result_init(result, action_name);
    if (action_name == NULL) {
        return result_error(result, "BAD_ACTION");
    }
    action = lookup_action(action_name);
    result->action = action;
    if (action == CAL_ACTION_NONE) {
        return result_error(result, "BAD_ACTION");
    }
    if (arg_count > 0U && args == NULL) {
        return result_error(result, "BAD_FRAME");
    }

    switch (action) {
        case CAL_ACTION_RESET:
            if (arg_count != 0U) {
                return result_error(result, "BAD_FRAME");
            }
            lock = cal_lock();
            if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
                cal_unlock(lock);
                return result_error(result, "BUSY");
            }
            default_state(&s_state);
            s_sections_set = 0U;
            cal_unlock(lock);
            return result_ok(result, action, "0");

        case CAL_ACTION_SET_VERSION: {
            uint32_t version;
            if (arg_count != 1U) {
                return result_error(result, "BAD_FRAME");
            }
            if (!parse_u32(args[0], &version)) {
                return result_error(result, "BAD_FRAME");
            }
            if (version < 1U) {
                return result_error(result, "RANGE");
            }
            lock = cal_lock();
            if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
                cal_unlock(lock);
                return result_error(result, "BUSY");
            }
            s_state.version = version;
            s_sections_set |= CAL_SECTION_VERSION;
            clear_verification_locked();
            recompute_complete_locked();
            cal_unlock(lock);
            return result_ok(result, action, "%lu|0", (unsigned long)version);
        }

        case CAL_ACTION_SET_MAP: {
            uint32_t map[4];
            uint8_t i;
            if (arg_count != 4U) {
                return result_error(result, "BAD_FRAME");
            }
            for (i = 0U; i < 4U; i++) {
                if (!parse_u32(args[i], &map[i])) {
                    return result_error(result, "BAD_FRAME");
                }
            }
            for (i = 0U; i < 4U; i++) {
                uint8_t j;
                if (map[i] < 1U || map[i] > 4U) {
                    return result_error(result, "RANGE");
                }
                for (j = 0U; j < i; j++) {
                    if (map[j] == map[i]) {
                        return result_error(result, "RANGE");
                    }
                }
            }
            lock = cal_lock();
            if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
                cal_unlock(lock);
                return result_error(result, "BUSY");
            }
            for (i = 0U; i < 4U; i++) {
                s_state.wheel_map[i] = (uint8_t)map[i];
            }
            s_sections_set |= CAL_SECTION_MAP;
            clear_verification_locked();
            recompute_complete_locked();
            cal_unlock(lock);
            return result_ok(result, action, "%lu|%lu|%lu|%lu|0",
                             (unsigned long)map[0], (unsigned long)map[1],
                             (unsigned long)map[2], (unsigned long)map[3]);
        }

        case CAL_ACTION_SET_SIGNS: {
            int32_t values[8];
            uint8_t i;
            if (arg_count != 8U) {
                return result_error(result, "BAD_FRAME");
            }
            for (i = 0U; i < 8U; i++) {
                if (!parse_i32(args[i], &values[i])) {
                    return result_error(result, "BAD_FRAME");
                }
                if (values[i] != 1 && values[i] != -1) {
                    return result_error(result, "RANGE");
                }
            }
            lock = cal_lock();
            if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
                cal_unlock(lock);
                return result_error(result, "BUSY");
            }
            for (i = 0U; i < 4U; i++) {
                s_state.encoder_sign[i] = (int8_t)values[i];
                s_state.motor_sign[i] = (int8_t)values[i + 4U];
            }
            s_sections_set |= CAL_SECTION_SIGNS;
            clear_verification_locked();
            recompute_complete_locked();
            cal_unlock(lock);
            return result_ok(
                result, action,
                "%ld|%ld|%ld|%ld|%ld|%ld|%ld|%ld|0",
                (long)values[0], (long)values[1], (long)values[2],
                (long)values[3], (long)values[4], (long)values[5],
                (long)values[6], (long)values[7]);
        }

        case CAL_ACTION_SET_WHEEL: {
            int32_t wheel;
            int32_t counts_per_m;
            int32_t pwm_start;
            int32_t pwm_deadzone;
            int32_t speed_deadzone;
            bool range_error;
            if (arg_count != 5U) {
                return result_error(result, "BAD_FRAME");
            }
            if (!parse_i32(args[0], &wheel) ||
                !parse_i32(args[1], &counts_per_m) ||
                !parse_i32(args[2], &pwm_start) ||
                !parse_i32(args[3], &pwm_deadzone) ||
                !parse_i32(args[4], &speed_deadzone)) {
                return result_error(result, "BAD_FRAME");
            }
            if (wheel < 0 || wheel > 3 ||
                counts_per_m < 100 || counts_per_m > 200000 ||
                pwm_start < 200 || pwm_start > 4000 ||
                pwm_deadzone < 0 || pwm_deadzone > pwm_start ||
                speed_deadzone < 0 || speed_deadzone > 50) {
                return result_error(result, "RANGE");
            }
            lock = cal_lock();
            if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
                cal_unlock(lock);
                return result_error(result, "BUSY");
            }
            range_error = pwm_start > (int32_t)s_state.pwm_max;
            if (!range_error) {
                s_state.counts_per_m[wheel] = (uint32_t)counts_per_m;
                s_state.pwm_start[wheel] = (uint16_t)pwm_start;
                s_state.pwm_deadzone[wheel] = (uint16_t)pwm_deadzone;
                s_state.speed_deadzone_mm_s[wheel] =
                    (uint16_t)speed_deadzone;
                s_sections_set |= CAL_SECTION_WHEEL(wheel);
                clear_verification_locked();
                recompute_complete_locked();
            }
            cal_unlock(lock);
            if (range_error) {
                return result_error(result, "RANGE");
            }
            return result_ok(result, action, "%ld|%ld|%ld|%ld|%ld|0",
                             (long)wheel, (long)counts_per_m,
                             (long)pwm_start, (long)pwm_deadzone,
                             (long)speed_deadzone);
        }

        case CAL_ACTION_SET_TURN: {
            int32_t forward;
            int32_t track;
            int32_t scale;
            if (arg_count != 3U) {
                return result_error(result, "BAD_FRAME");
            }
            if (!parse_i32(args[0], &forward) ||
                !parse_i32(args[1], &track) ||
                !parse_i32(args[2], &scale)) {
                return result_error(result, "BAD_FRAME");
            }
            if (forward < 800 || forward > 1200 ||
                track < 50 || track > 1000 ||
                scale < 500 || scale > 1500) {
                return result_error(result, "RANGE");
            }
            lock = cal_lock();
            if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
                cal_unlock(lock);
                return result_error(result, "BUSY");
            }
            s_state.forward_scale_permille = (uint16_t)forward;
            s_state.turn_effective_track_mm = (uint16_t)track;
            s_state.turn_scale_permille = (uint16_t)scale;
            s_sections_set |= CAL_SECTION_TURN;
            clear_verification_locked();
            recompute_complete_locked();
            cal_unlock(lock);
            return result_ok(result, action, "%ld|%ld|%ld|0",
                             (long)forward, (long)track, (long)scale);
        }

        case CAL_ACTION_SET_LIMITS: {
            int32_t max_speed;
            int32_t pwm_max;
            uint16_t highest_start = 0U;
            uint8_t i;
            bool range_error = false;
            if (arg_count != 2U) {
                return result_error(result, "BAD_FRAME");
            }
            if (!parse_i32(args[0], &max_speed) ||
                !parse_i32(args[1], &pwm_max)) {
                return result_error(result, "BAD_FRAME");
            }
            if (max_speed < 50 || max_speed > 200 ||
                pwm_max < 200 || pwm_max > 4000) {
                return result_error(result, "RANGE");
            }
            lock = cal_lock();
            if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
                cal_unlock(lock);
                return result_error(result, "BUSY");
            }
            for (i = 0U; i < 4U; i++) {
                if (s_state.pwm_start[i] > highest_start) {
                    highest_start = s_state.pwm_start[i];
                }
            }
            if (pwm_max < (int32_t)highest_start) {
                range_error = true;
            } else {
                s_state.max_speed_mm_s = (uint16_t)max_speed;
                s_state.pwm_max = (uint16_t)pwm_max;
                s_sections_set |= CAL_SECTION_LIMITS;
                clear_verification_locked();
                recompute_complete_locked();
            }
            cal_unlock(lock);
            if (range_error) {
                return result_error(result, "RANGE");
            }
            return result_ok(result, action, "%ld|%ld|0",
                             (long)max_speed, (long)pwm_max);
        }

        case CAL_ACTION_GET: {
            calibration_get_section_t section;
            int32_t wheel = -1;
            if (arg_count < 1U || arg_count > 2U) {
                return result_error(result, "BAD_FRAME");
            }
            if (!parse_get_section(args[0], &section)) {
                return result_error(result, "BAD_ACTION");
            }
            if (section == CAL_GET_WHEEL) {
                if (arg_count != 2U) {
                    return result_error(result, "BAD_FRAME");
                }
                if (!parse_i32(args[1], &wheel)) {
                    return result_error(result, "BAD_FRAME");
                }
                if (wheel < 0 || wheel > 3) {
                    return result_error(result, "RANGE");
                }
            } else if (arg_count != 1U) {
                return result_error(result, "BAD_FRAME");
            }
            calibration_get_state(&snapshot);
            if (!build_get_payload(&snapshot, section, wheel, payload,
                                   sizeof(payload))) {
                return result_error(result, "RANGE");
            }
            return result_ok(result, action, "%s", payload);
        }

        case CAL_ACTION_CHECK: {
            unsigned calibrated;
            unsigned verified;
            if (arg_count != 0U) {
                return result_error(result, "BAD_FRAME");
            }
            lock = cal_lock();
            if (s_state.complete == 0U ||
                !calibration_params_valid(&s_state)) {
                cal_unlock(lock);
                return result_error(result, "INCOMPLETE");
            }
            s_state.calibrated =
                (s_state.fault == (uint8_t)MOTION_FAULT_NONE) ? 1U : 0U;
            calibrated = (unsigned)s_state.calibrated;
            verified = (unsigned)s_state.verified_mask;
            cal_unlock(lock);
            return result_ok(result, action, "1|%u|%u", calibrated,
                             verified);
        }

        case CAL_ACTION_STOP:
            if (arg_count != 0U) {
                return result_error(result, "BAD_FRAME");
            }
            lock = cal_lock();
            if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
                if (s_backend.stop != NULL) {
                    s_backend.stop();
                }
                s_state.test.state = (uint8_t)CAL_TEST_STATE_ABORTED;
                s_state.test.fault = (uint8_t)MOTION_FAULT_STOPPED;
            }
            cal_unlock(lock);
            return result_ok(result, action, "1");

        case CAL_ACTION_CLEAR_FAULT:
            if (arg_count != 0U) {
                return result_error(result, "BAD_FRAME");
            }
            lock = cal_lock();
            if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
                cal_unlock(lock);
                return result_error(result, "BUSY");
            }
            s_state.fault = (uint8_t)MOTION_FAULT_NONE;
            s_state.calibrated = 0U;
            cal_unlock(lock);
            return result_ok(result, action, "0");

        case CAL_ACTION_RAW:
        case CAL_ACTION_WHEEL:
        case CAL_ACTION_STRAIGHT:
        case CAL_ACTION_TURN:
        case CAL_ACTION_STRAIGHT_DISTANCE:
        case CAL_ACTION_TURN_ANGLE: {
            calibration_motion_request_t request;
            uint32_t duration_or_timeout = 0U;
            memset(&request, 0, sizeof(request));
            request.action = action;
            request.wheel = -1;

            if (action == CAL_ACTION_RAW) {
                int32_t wheel;
                int32_t pulse;
                int32_t duration;
                if (arg_count != 3U) {
                    return result_error(result, "BAD_FRAME");
                }
                if (!parse_i32(args[0], &wheel) ||
                    !parse_i32(args[1], &pulse) ||
                    !parse_i32(args[2], &duration)) {
                    return result_error(result, "BAD_FRAME");
                }
                if (wheel < 0 || wheel > 3 ||
                    duration < 50 || duration > 2000) {
                    return result_error(result, "RANGE");
                }
                calibration_get_state(&snapshot);
                if (pulse != 0) {
                    int64_t mag =
                        (pulse < 0) ? -(int64_t)pulse : (int64_t)pulse;
                    if (mag < 200 || mag > (int64_t)snapshot.pwm_max) {
                        return result_error(result, "RANGE");
                    }
                }
                request.wheel = wheel;
                request.value = pulse;
                request.duration_ms = (uint32_t)duration;
                duration_or_timeout = request.duration_ms;
            } else if (action == CAL_ACTION_WHEEL) {
                int32_t wheel;
                int32_t speed;
                int32_t duration;
                int64_t mag;
                if (arg_count != 3U) {
                    return result_error(result, "BAD_FRAME");
                }
                if (!parse_i32(args[0], &wheel) ||
                    !parse_i32(args[1], &speed) ||
                    !parse_i32(args[2], &duration)) {
                    return result_error(result, "BAD_FRAME");
                }
                mag = (speed < 0) ? -(int64_t)speed : (int64_t)speed;
                calibration_get_state(&snapshot);
                if (wheel < 0 || wheel > 3 ||
                    duration < 50 || duration > 2000 ||
                    mag < 50 || mag > (int64_t)snapshot.max_speed_mm_s) {
                    return result_error(result, "RANGE");
                }
                request.wheel = wheel;
                request.value = speed;
                request.duration_ms = (uint32_t)duration;
                duration_or_timeout = request.duration_ms;
            } else if (action == CAL_ACTION_STRAIGHT) {
                int32_t speed;
                int32_t duration;
                if (arg_count != 2U) {
                    return result_error(result, "BAD_FRAME");
                }
                if (!parse_i32(args[0], &speed) ||
                    !parse_i32(args[1], &duration)) {
                    return result_error(result, "BAD_FRAME");
                }
                calibration_get_state(&snapshot);
                if (speed < 50 ||
                    speed > (int32_t)snapshot.max_speed_mm_s ||
                    duration < 50 || duration > 2000) {
                    return result_error(result, "RANGE");
                }
                request.value = speed;
                request.duration_ms = (uint32_t)duration;
                duration_or_timeout = request.duration_ms;
            } else if (action == CAL_ACTION_TURN) {
                int32_t rate;
                int32_t duration;
                int64_t mag;
                if (arg_count != 2U) {
                    return result_error(result, "BAD_FRAME");
                }
                if (!parse_i32(args[0], &rate) ||
                    !parse_i32(args[1], &duration)) {
                    return result_error(result, "BAD_FRAME");
                }
                mag = (rate < 0) ? -(int64_t)rate : (int64_t)rate;
                if (duration < 50 || duration > 2000 ||
                    mag < 5000 || mag > 30000) {
                    return result_error(result, "RANGE");
                }
                request.value = rate;
                request.duration_ms = (uint32_t)duration;
                duration_or_timeout = request.duration_ms;
            } else if (action == CAL_ACTION_STRAIGHT_DISTANCE) {
                int32_t distance;
                int32_t speed;
                if (arg_count != 2U) {
                    return result_error(result, "BAD_FRAME");
                }
                if (!parse_i32(args[0], &distance) ||
                    !parse_i32(args[1], &speed)) {
                    return result_error(result, "BAD_FRAME");
                }
                calibration_get_state(&snapshot);
                if (distance < 50 || distance > 1000 ||
                    speed < 50 ||
                    speed > (int32_t)snapshot.max_speed_mm_s) {
                    return result_error(result, "RANGE");
                }
                duration_or_timeout = derived_timeout_ms(
                    (uint32_t)distance, (uint32_t)speed);
                request.value = distance;
                request.speed_mm_s = speed;
                request.duration_ms = duration_or_timeout;
            } else {
                int32_t angle;
                int32_t rate;
                int64_t abs_angle;
                if (arg_count != 2U) {
                    return result_error(result, "BAD_FRAME");
                }
                if (!parse_i32(args[0], &angle) ||
                    !parse_i32(args[1], &rate)) {
                    return result_error(result, "BAD_FRAME");
                }
                abs_angle = (angle < 0) ? -(int64_t)angle : (int64_t)angle;
                if (abs_angle < 3000 || abs_angle > 180000 ||
                    rate < 5000 || rate > 30000) {
                    return result_error(result, "RANGE");
                }
                duration_or_timeout =
                    derived_timeout_ms((uint32_t)abs_angle, (uint32_t)rate);
                request.value = angle;
                request.speed_mm_s = rate;
                request.duration_ms = duration_or_timeout;
            }
            (void)snprintf(payload, sizeof(payload), "ACCEPTED|%lu",
                           (unsigned long)duration_or_timeout);
            return submit_test_request(action, &request, payload, result);
        }

        default:
            return result_error(result, "BAD_ACTION");
    }
}

void calibration_set_test_running(const calibration_motion_request_t *request)
{
    uint32_t lock;

    if (request == NULL) {
        return;
    }
    lock = cal_lock();
    memset(&s_state.test, 0, sizeof(s_state.test));
    s_state.test.state = (uint8_t)CAL_TEST_STATE_RUNNING;
    s_state.test.action = (uint8_t)test_action_from_cal(request->action);
    s_state.test.fault = (uint8_t)MOTION_FAULT_NONE;
    s_state.test.wheel = request->wheel;
    s_state.test.duration_ms = request->duration_ms;
    s_state.test.wheel = (request->action == CAL_ACTION_RAW ||
                          request->action == CAL_ACTION_WHEEL)
                             ? request->wheel
                             : -1;
    cal_unlock(lock);
}

void calibration_set_test_progress(int32_t enc[CALIBRATION_WHEEL_COUNT],
                                   int32_t distance_mm,
                                   int32_t heading_delta_mdeg,
                                   uint32_t elapsed_ms)
{
    uint32_t lock = cal_lock();
    uint8_t i;

    if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
        if (enc != NULL) {
            for (i = 0U; i < CALIBRATION_WHEEL_COUNT; i++) {
                s_state.test.enc[i] = enc[i];
            }
        }
        s_state.test.distance_mm = distance_mm;
        s_state.test.heading_delta_mdeg = heading_delta_mdeg;
        s_state.test.elapsed_ms = elapsed_ms;
    }
    cal_unlock(lock);
}

void calibration_complete_test(void)
{
    uint32_t lock = cal_lock();

    if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
        s_state.test.state = (uint8_t)CAL_TEST_STATE_COMPLETED;
        s_state.test.fault = (uint8_t)MOTION_FAULT_NONE;
    }
    cal_unlock(lock);
}

void calibration_abort_test(motion_fault_t test_fault)
{
    uint32_t lock = cal_lock();

    if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
        s_state.test.state = (uint8_t)CAL_TEST_STATE_ABORTED;
        s_state.test.fault = (uint8_t)test_fault;
    }
    cal_unlock(lock);
}

void calibration_fail_test(motion_fault_t test_fault, bool latch_fault)
{
    uint32_t lock = cal_lock();

    if (s_state.test.state == (uint8_t)CAL_TEST_STATE_RUNNING) {
        s_state.test.state = (uint8_t)CAL_TEST_STATE_FAULT;
        s_state.test.fault = (uint8_t)test_fault;
    }
    if (latch_fault) {
        s_state.fault = (uint8_t)test_fault;
        s_state.verified_mask = 0U;
        s_state.calibrated = 0U;
    }
    cal_unlock(lock);
}

void calibration_set_fault(motion_fault_t fault)
{
    uint32_t lock = cal_lock();

    s_state.fault = (uint8_t)fault;
    if (fault != MOTION_FAULT_NONE) {
        s_state.verified_mask = 0U;
        s_state.calibrated = 0U;
    }
    cal_unlock(lock);
}

void calibration_update_verified_mask(uint8_t mask, uint8_t clear_mask)
{
    uint32_t lock = cal_lock();

    s_state.verified_mask = (uint8_t)((s_state.verified_mask & (uint8_t)~clear_mask) |
                                      (mask & 0x0FU));
    cal_unlock(lock);
}
