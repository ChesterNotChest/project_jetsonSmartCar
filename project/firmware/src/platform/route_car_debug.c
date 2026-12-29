#include "platform/route_car_debug.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "platform/board_init.h"

typedef struct {
    route_car_debug_writer_t writer;
    route_car_debug_system_t system;
} route_car_debug_state_t;

static route_car_debug_state_t s_debug_state;

/* Fixed small static state budget: writer + system snapshot <= 160 bytes. */
typedef char route_car_debug_state_budget[
    (sizeof(route_car_debug_state_t) <= 160U) ? 1 : -1];

static const char *reset_reason_name(uint32_t reason)
{
    switch ((board_reset_reason_t)reason) {
        case BOARD_RESET_POWER_ON:
            return "POWER_ON";
        case BOARD_RESET_PIN:
            return "PIN";
        case BOARD_RESET_SOFTWARE:
            return "SOFTWARE";
        case BOARD_RESET_WATCHDOG:
            return "WATCHDOG";
        case BOARD_RESET_WINDOW_WATCHDOG:
            return "WINDOW_WATCHDOG";
        case BOARD_RESET_LOW_POWER:
            return "LOW_POWER";
        case BOARD_RESET_UNKNOWN:
        default:
            return "UNKNOWN";
    }
}

static void copy_text(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0U) {
        return;
    }
    if (src == NULL) {
        src = "UNKNOWN";
    }
    (void)snprintf(dst, cap, "%s", src);
}

static void write_line(const char *line, int len, size_t cap)
{
    uint32_t out_len;

    if (line == NULL || len <= 0 || s_debug_state.writer == NULL) {
        return;
    }
    out_len = (uint32_t)len;
    if ((size_t)out_len >= cap) {
        out_len = (uint32_t)(cap - 1U);
    }
    s_debug_state.writer(line, out_len);
}

void route_car_debug_boot_init(void)
{
    memset(&s_debug_state, 0, sizeof(s_debug_state));
    s_debug_state.system.debug_build = (uint32_t)(ROUTE_CAR_DEBUG != 0 ? 1U : 0U);
    copy_text(s_debug_state.system.reset_reason,
              sizeof(s_debug_state.system.reset_reason), "UNKNOWN");
    copy_text(s_debug_state.system.boot_stage,
              sizeof(s_debug_state.system.boot_stage), "init");
    copy_text(s_debug_state.system.boot_error,
              sizeof(s_debug_state.system.boot_error), "NONE");
}

void route_car_debug_set_writer(route_car_debug_writer_t writer)
{
    s_debug_state.writer = writer;
}

void route_car_debug_record_board(uint32_t reset_flags, uint32_t reset_reason)
{
    s_debug_state.system.reset_flags = reset_flags;
    copy_text(s_debug_state.system.reset_reason,
              sizeof(s_debug_state.system.reset_reason),
              reset_reason_name(reset_reason));
}

void route_car_debug_record_resources(const route_car_debug_resources_t *info)
{
    route_car_debug_system_t *sys;

    if (info == NULL) {
        return;
    }
    sys = &s_debug_state.system;
    sys->threads = info->threads;
    sys->queues = info->queues;
    sys->mutexes = info->mutexes;
    sys->rx_ring_bytes = info->rx_ring_bytes;
    sys->tx_ring_bytes = info->tx_ring_bytes;
    sys->resources_initialized = info->resources_initialized;
    sys->resources_started = info->resources_started;
    sys->resources_failed = info->resources_failed;
    sys->resources_failed_mask = info->resources_failed_mask;
    sys->heap_valid = info->heap_valid;
    sys->heap_total_bytes = info->heap_total_bytes;
    sys->heap_used_bytes = info->heap_used_bytes;
    sys->heap_free_bytes = info->heap_free_bytes;
    sys->heap_max_free_node = info->heap_max_free_node;
    sys->static_buffer_bytes = info->static_buffer_bytes;
    sys->ram_limit_bytes = info->ram_limit_bytes;
}

void route_car_debug_boot_success(void)
{
    route_car_debug_system_t *sys = &s_debug_state.system;

    sys->boot_ok = 1U;
    sys->boot_failed = 0U;
    sys->boot_rc = 0;
    sys->boot_resource_mask = 0U;
    copy_text(sys->boot_stage, sizeof(sys->boot_stage), "ready");
    copy_text(sys->boot_error, sizeof(sys->boot_error), "NONE");
}

void route_car_debug_boot_fail(const char *stage, const char *error, int rc,
                               uint32_t resource_mask)
{
    route_car_debug_system_t *sys = &s_debug_state.system;
    char line[ROUTE_CAR_DEBUG_BOOT_FAIL_MAX_BYTES];
    int len;

    sys->boot_ok = 0U;
    sys->boot_failed = 1U;
    sys->boot_rc = (int32_t)rc;
    sys->boot_resource_mask = resource_mask;
    copy_text(sys->boot_stage, sizeof(sys->boot_stage), stage);
    copy_text(sys->boot_error, sizeof(sys->boot_error), error);

    len = (int)snprintf(line, sizeof(line),
                        "[ROUTE_CAR] boot fail stage=%s error=%s rc=%d mask=0x%08lX\r\n",
                        stage != NULL ? stage : "unknown",
                        error != NULL ? error : "UNKNOWN", rc,
                        (unsigned long)resource_mask);
    write_line(line, len, sizeof(line));
}

void route_car_debug_stage_begin(const char *stage)
{
#if ROUTE_CAR_DEBUG
    char line[64];
    int len;

    if (stage == NULL) {
        return;
    }
    len = (int)snprintf(line, sizeof(line),
                        "[ROUTE_CAR] stage=%s begin\r\n", stage);
    write_line(line, len, sizeof(line));
#else
    (void)stage;
#endif
}

void route_car_debug_stage_end(const char *stage, int rc)
{
#if ROUTE_CAR_DEBUG
    char line[64];
    int len;

    if (stage == NULL) {
        return;
    }
    len = (int)snprintf(line, sizeof(line),
                        "[ROUTE_CAR] stage=%s end rc=%d\r\n", stage, rc);
    write_line(line, len, sizeof(line));
#else
    (void)stage;
    (void)rc;
#endif
}

int route_car_debug_get_system(route_car_debug_system_t *out)
{
    if (out == NULL) {
        return -1;
    }
    *out = s_debug_state.system;
    return 0;
}
