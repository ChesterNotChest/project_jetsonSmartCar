#include "route_car_main.h"

#include <stdio.h>

#include "ohos_init.h"
#include "platform/board_init.h"
#include "platform/route_car_hooks.h"
#include "platform/route_car_resources.h"
#include "serial/uart1_port.h"

static bool s_entry_called;
static bool s_startup_ok;

static void route_car_fail_safe(void)
{
    board_park_motors();
    board_led_set_mode(BOARD_LED_MODE_FAULT);
    route_car_resources_abort();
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

    board_init();
    if (!board_check_linker_heap() ||
        !route_car_budget_check(0U)) {
        route_car_fail_safe();
        return;
    }
    if (route_car_resources_init() != 0) {
        route_car_fail_safe();
        return;
    }
    if (route_car_modules_init() != 0) {
        route_car_fail_safe();
        return;
    }

    board_led_set_mode(BOARD_LED_MODE_STANDBY);
    route_car_print_banner();
    s_startup_ok = true;
    route_car_resources_start();
}

bool route_car_startup_ok(void)
{
    return s_startup_ok;
}

APP_FEATURE_INIT(RouteCarEntry);
