#include "route_car_hooks.h"

#include "route_car_debug.h"
#include "route_car_resources.h"
#include "uart1_port.h"

__attribute__((weak)) int route_car_calibration_restore(void)
{
    return 0;
}

int route_car_modules_init(void)
{
    route_car_debug_stage_begin("uart1");
    if (!uart1_port_ensure_init(UART1_PORT_BAUDRATE)) {
        route_car_debug_stage_end("uart1", -1);
        return -1;
    }
    route_car_debug_stage_end("uart1", 0);

    route_car_debug_stage_begin("motion");
    if (route_car_motion_init() != 0) {
        route_car_debug_stage_end("motion", -2);
        return -2;
    }
    route_car_debug_stage_end("motion", 0);

    route_car_debug_stage_begin("calibration");
    if (route_car_calibration_restore() != 0) {
        route_car_debug_stage_end("calibration", -5);
        return -5;
    }
    route_car_debug_stage_end("calibration", 0);

    route_car_debug_stage_begin("serial");
    if (route_car_serial_init() != 0) {
        route_car_debug_stage_end("serial", -3);
        return -3;
    }
    route_car_debug_stage_end("serial", 0);

    route_car_debug_stage_begin("sampling");
    if (route_car_sampling_init() != 0) {
        route_car_debug_stage_end("sampling", -4);
        return -4;
    }
    route_car_debug_stage_end("sampling", 0);
    return 0;
}

/* Weak default hooks: later changes override the relevant symbols strongly. */
__attribute__((weak)) int route_car_motion_init(void)
{
    return 0;
}

__attribute__((weak)) int route_car_serial_init(void)
{
    return 0;
}

__attribute__((weak)) int route_car_sampling_init(void)
{
    return 0;
}

__attribute__((weak)) void route_car_motion_step(void)
{
}

__attribute__((weak)) void route_car_serial_rx_thread_body(void)
{
    for (;;) {
        osDelay(route_car_ms_to_ticks(100U));
    }
}

__attribute__((weak)) void route_car_serial_tx_thread_body(void)
{
    for (;;) {
        osDelay(route_car_ms_to_ticks(100U));
    }
}

__attribute__((weak)) void route_car_sampling_thread_body(void)
{
    for (;;) {
        osDelay(route_car_ms_to_ticks(100U));
    }
}
