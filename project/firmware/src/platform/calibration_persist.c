#include "calibration_persist.h"
#include "flash_store.h"
#include "motion/motion_control.h"
#include <stdio.h>
#include <string.h>

static uint32_t s_generation;

static int restore(void)
{
    uint8_t blob[CALIBRATION_BLOB_MAX_BYTES];
    size_t length;
    uint32_t generation;
    int rc = flash_store_load(blob, sizeof(blob), &length, &generation);
    if (rc != FLASH_STORE_OK) return rc;
    if (calibration_import_blob(blob, length) != 0) return FLASH_STORE_INVALID;
    calibration_state_t state;
    calibration_get_state(&state);
    memset(&state.test, 0, sizeof(state.test));
    state.test.wheel = -1;
    if (calibration_import_state(&state) != 0) return FLASH_STORE_INVALID;
    s_generation = generation;
    return 0;
}

int route_car_calibration_restore(void)
{
    flash_store_at32_init();
    s_generation = 0;
    /* Invalid/empty storage leaves the motion driver's initial uncalibrated state. */
    (void)restore();
    return 0;
}

uint32_t calibration_persist_generation(void)
{
    return s_generation;
}

int calibration_persist_command(const char *action, calibration_result_t *result)
{
    calibration_state_t state;
    motion_wheel_state_t wheels[4];
    uint8_t blob[CALIBRATION_BLOB_MAX_BYTES];
    size_t length;
    int rc = FLASH_STORE_INVALID;
    if (!action || !result) return -1;
    memset(result, 0, sizeof(*result));
    snprintf(result->action_name, sizeof(result->action_name), "%s", action);
    calibration_get_state(&state);
    if (strcmp(action, "DIAG") == 0) {
        flash_store_info_t info;
        flash_store_info(&info);
        result->ok = true;
        snprintf(result->payload, sizeof(result->payload),
                 "%lu|%lu|%lu|%d|%08lX|%u|%u|%lu|%u|%u|%u|%s",
                 (unsigned long)info.schema, (unsigned long)info.length,
                 (unsigned long)info.generation, info.slot, (unsigned long)info.crc,
                 (unsigned)info.valid[0], (unsigned)info.valid[1],
                 (unsigned long)state.version, (unsigned)state.complete,
                 (unsigned)state.calibrated, (unsigned)state.verified_mask,
                 calibration_fault_name(state.fault));
        return 0;
    }
    motion_get_wheel_state(wheels);
    for (unsigned i = 0; i < 4; ++i) {
        if (wheels[i].target_mm_s || wheels[i].pwm_out ||
            wheels[i].speed_mm_s > 10 || wheels[i].speed_mm_s < -10) {
            strcpy(result->error_code, "BUSY");
            return -1;
        }
    }
    if (calibration_test_is_active()) {
        strcpy(result->error_code, "BUSY");
        return -1;
    }
    if (strcmp(action, "SAVE") == 0) {
        if (!state.calibrated || !calibration_params_valid(&state) || state.fault) {
            strcpy(result->error_code, "NOT_CALIBRATED");
            return -1;
        }
        if (calibration_export_blob(blob, sizeof(blob), &length) != 0) {
            strcpy(result->error_code, "RANGE");
            return -1;
        }
        rc = flash_store_save(blob, length, true);
        if (rc == 0) {
            flash_store_info_t info;
            flash_store_info(&info);
            s_generation = info.generation;
        }
    } else if (strcmp(action, "LOAD") == 0) {
        rc = restore();
    } else if (strcmp(action, "DEFAULTS") == 0) {
        int reset_rc = calibration_command("RESET", NULL, 0, result);
        strcpy(result->action_name, "DEFAULTS");
        if (reset_rc == 0) strcpy(result->payload, "0");
        return reset_rc;
    } else {
        strcpy(result->error_code, "BAD_ACTION");
        return -1;
    }
    if (rc != 0) {
        strcpy(result->error_code, rc == FLASH_STORE_EMPTY ? "PERSIST_EMPTY" : "PERSIST_IO");
        return -1;
    }
    calibration_get_state(&state);
    result->ok = true;
    snprintf(result->payload, sizeof(result->payload), "%lu|%u",
             (unsigned long)s_generation, (unsigned)state.calibrated);
    return 0;
}
