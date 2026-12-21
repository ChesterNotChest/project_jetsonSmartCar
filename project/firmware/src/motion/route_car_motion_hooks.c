/*
 * Strong route_car platform hooks for change 02 motion/calibration.
 * Replaces the weak defaults in platform/route_car_hooks.c without modifying
 * platform sources. mission_step(now_ms) is a weak consumer hook at the end
 * of each motion cycle; change 04 provides a strong override.
 */
#include "motion_control.h"
#include "route_car_hooks.h"

int route_car_motion_init(void)
{
    return motion_control_init();
}

void route_car_motion_step(void)
{
    uint32_t now_ms = motion_control_step();
    mission_step(now_ms);
}

__attribute__((weak)) void mission_step(uint32_t now_ms)
{
    (void)now_ms;
}
