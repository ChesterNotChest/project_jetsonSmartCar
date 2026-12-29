#include "route_car_main.h"

#include <stdio.h>

#include "ohos_init.h"
#include "platform/board_init.h"
#include "platform/route_car_debug.h"
#include "platform/route_car_hooks.h"
#include "platform/route_car_resources.h"
#include "serial/uart1_port.h"

static bool s_entry_called;
static bool s_startup_ok;

static void route_car_boot_console_write(const char *data, uint32_t len)
{
    uart1_port_console_write(data, len);
}

static void route_car_fail_safe(void)
{
    board_park_motors();
    board_led_set_mode(BOARD_LED_MODE_FAULT);
    route_car_resources_abort();
}

static const char *route_car_module_error_name(int rc)
{
    switch (rc) {
        case -1:
            return "UART_INIT";
        case -2:
            return "MOTION_INIT";
        case -3:
            return "SERIAL_INIT";
        case -4:
            return "SAMPLING_INIT";
        case -5:
            return "CALIBRATION_INIT";
        default:
            return "MODULE_INIT";
    }
}

static void route_car_fail_start(const char *stage, const char *error, int rc)
{
    route_car_debug_boot_fail(stage, error, rc,
                              route_car_resources_failed_mask());
    route_car_fail_safe();
}

static void route_car_print_banner(void)
{
    const route_car_heap_snapshot_t *heap = route_car_resources_heap_snapshot();
    char line[224];
    int len;

    len = snprintf(line, sizeof(line),
                   "\r\n[ROUTE_CAR] foundation ready\r\n"
                   "[ROUTE_CAR] threads=%u queues=%u mutexes=%u heap_free=%lu heap_total=%lu\r\n",
                   ROUTE_CAR_THREAD_COUNT, ROUTE_CAR_QUEUE_COUNT,
                   ROUTE_CAR_MUTEX_COUNT,
                   (unsigned long)(heap->valid ? heap->free_after : 0U),
                   (unsigned long)(heap->valid ? heap->total_bytes : 0U));
    if (len > 0) {
        if ((uint32_t)len >= (uint32_t)sizeof(line)) {
            len = (int)(sizeof(line) - 1U);
        }
        uart1_port_console_write(line, (uint32_t)len);
    }
}

void RouteCarEntry(void)
{
    if (s_entry_called) {
        if (!s_startup_ok) {
            route_car_fail_safe();
        }
        return;
    }
    s_entry_called = true;
    s_startup_ok = false;

    route_car_debug_boot_init();
    route_car_debug_set_writer(route_car_boot_console_write);
    board_init();
    /* Initialize USART1 early so heap/budget/module failures can still emit
     * their bounded stage/error/mask line. Idempotent with modules_init. */
    (void)uart1_port_ensure_init(UART1_PORT_BAUDRATE);
    route_car_debug_record_board(board_reset_flags(),
                                 (uint32_t)board_reset_reason());

    if (!board_check_linker_heap()) {
        route_car_fail_start("heap", "HEAP_RANGE", -1);
        return;
    }
    if (!route_car_budget_check(0U)) {
        route_car_fail_start("budget", "RAM_BUDGET", -1);
        return;
    }

    route_car_debug_stage_begin("resources");
    if (route_car_resources_init() != 0) {
        route_car_debug_stage_end("resources", -1);
        route_car_fail_start("resources", "RESOURCE_INIT", -1);
        return;
    }
    route_car_debug_stage_end("resources", 0);

    route_car_debug_stage_begin("modules");
    {
        int rc = route_car_modules_init();
        if (rc != 0) {
            route_car_debug_stage_end("modules", rc);
            route_car_fail_start("modules", route_car_module_error_name(rc), rc);
            return;
        }
        route_car_debug_stage_end("modules", 0);
    }

    board_led_set_mode(BOARD_LED_MODE_STANDBY);
    route_car_print_banner();
    s_startup_ok = true;
    route_car_resources_start();
    route_car_debug_boot_success();
}

bool route_car_startup_ok(void)
{
    return s_startup_ok;
}

APP_FEATURE_INIT(RouteCarEntry);
