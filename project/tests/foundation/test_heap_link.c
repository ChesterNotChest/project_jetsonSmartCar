#include <stdio.h>

#include "board_init.h"
#include "route_car_hooks.h"
#include "route_car_main.h"
#include "route_car_resources.h"
#include "stubs.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                         \
        }                                                                     \
    } while (0)

static uint32_t g_init_calls;

int route_car_motion_init(void) { g_init_calls++; return 0; }
int route_car_serial_init(void) { g_init_calls++; return 0; }
int route_car_sampling_init(void) { g_init_calls++; return 0; }

int main(void)
{
    stub_reset_all();
    stub_uart_set_auto_tx(1U);
    g_init_calls = 0U;

    CHECK(!board_check_linker_heap());
    RouteCarEntry();
    CHECK(!route_car_startup_ok());
    CHECK(!route_car_resources_initialized());
    CHECK(!route_car_resources_started());
    CHECK(route_car_resources_failed());
    CHECK(route_car_resources_failed_mask() == 0U);
    CHECK(stub_os_create_calls() == 0U);
    CHECK(g_init_calls == 0U);
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);
    CHECK(board_led_is_on());
    CHECK(stub_uart_tx_count() > 0U);
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] boot fail "));
    CHECK(stub_uart_tx_contains("stage=heap error=HEAP_RANGE rc=-1 mask=0x00000000"));
    printf("PASS startup.bad_linker_heap_fails_safe\n");
    return 0;
}
