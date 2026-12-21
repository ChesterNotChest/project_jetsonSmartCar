/*
 * Host-only backing for standalone calibration_diag.py: real
 * platform/flash_store.c + platform/calibration_persist.c are linked and use
 * this in-memory two-page Flash image.  This is not part of firmware.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "motion/motion_control.h"
#include "platform/flash_store.h"

static uint8_t s_flash[2U * FLASH_STORE_PAGE_BYTES];
static bool s_flash_initialized;

static int host_read(uint32_t offset, void *data, size_t size)
{
    if (data == NULL || offset > sizeof(s_flash) ||
        size > sizeof(s_flash) - offset) {
        return -1;
    }
    memcpy(data, s_flash + offset, size);
    return 0;
}

static int host_erase(uint32_t page)
{
    if (page >= 2U) {
        return -1;
    }
    memset(s_flash + page * FLASH_STORE_PAGE_BYTES, 0xFF,
           FLASH_STORE_PAGE_BYTES);
    return 0;
}

static int host_program(uint32_t offset, uint32_t word)
{
    if (offset > sizeof(s_flash) || 4U > sizeof(s_flash) - offset) {
        return -1;
    }
    memcpy(s_flash + offset, &word, sizeof(word));
    return 0;
}

void flash_store_at32_init(void)
{
    flash_store_backend_t backend;
    if (!s_flash_initialized) {
        memset(s_flash, 0xFF, sizeof(s_flash));
        s_flash_initialized = true;
    }
    backend.read = host_read;
    backend.erase = host_erase;
    backend.program = host_program;
    flash_store_init(&backend);
}

void motion_get_wheel_state(motion_wheel_state_t out[MOTION_WHEEL_COUNT])
{
    if (out != NULL) {
        memset(out, 0, sizeof(motion_wheel_state_t) * MOTION_WHEEL_COUNT);
    }
}
