#include <stdio.h>

#include "motion_control.h"
#include "motion_stubs.h"
#include "route_car_hooks.h"
#include "test_common.h"

static uint32_t g_mission_calls;
static uint32_t g_mission_last_ms;

void mission_step(uint32_t now_ms)
{
    g_mission_calls++;
    g_mission_last_ms = now_ms;
}

int main(void)
{
    stub_motion_reset_all();
    stub_os_set_tick_hz(1000U);
    stub_os_set_tick(50U);
    CHECK(route_car_motion_init() == 0);
    CHECK(motion_control_is_initialized());
    CHECK(motion_motor_ready());
    CHECK(test_load_calibration(1U) == 0);

    g_mission_calls = 0U;
    route_car_motion_step();
    CHECK(g_mission_calls == 1U);
    CHECK(g_mission_last_ms == 50U);

    stub_os_set_tick(60U);
    route_car_motion_step();
    CHECK(g_mission_calls == 2U);
    CHECK(g_mission_last_ms == 60U);

    printf("test_motion_hooks PASS\n");
    return 0;
}
