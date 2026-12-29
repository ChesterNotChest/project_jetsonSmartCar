#include <stdio.h>

#include "motor_driver.h"
#include "motion_stubs.h"
#include "test_common.h"
#include "wheel_map.h"

static int test_validity(void)
{
    const uint8_t good[4] = {1U, 2U, 3U, 4U};
    const uint8_t perm[4] = {2U, 4U, 1U, 3U};
    const uint8_t dup[4] = {1U, 2U, 2U, 4U};
    const uint8_t range[4] = {0U, 2U, 3U, 4U};
    const int8_t signs[4] = {1, -1, 1, -1};
    const int8_t bad_signs[4] = {1, 0, 1, -1};

    CHECK(wheel_map_is_valid(good));
    CHECK(wheel_map_is_valid(perm));
    CHECK(!wheel_map_is_valid(dup));
    CHECK(!wheel_map_is_valid(range));
    CHECK(wheel_signs_valid(signs));
    CHECK(!wheel_signs_valid(bad_signs));
    return 0;
}

static int test_encoder_map_and_sign(void)
{
    const uint8_t map[4] = {2U, 1U, 4U, 3U};
    const int8_t enc_sign[4] = {1, -1, -1, 1};
    const int32_t physical[4] = {50, -20, 30, -10};
    int32_t logical[4];

    wheel_map_encoder_to_logical(map, enc_sign, physical, logical);
    CHECK(logical[0] == -20);
    CHECK(logical[1] == -50);
    CHECK(logical[2] == 10);
    CHECK(logical[3] == 30);

    /* Changing motor_sign does not affect encoder mapping. */
    {
        const int8_t motor_sign[4] = {-1, 1, -1, 1};
        int32_t again[4];
        (void)motor_sign;
        wheel_map_encoder_to_logical(map, enc_sign, physical, again);
        CHECK(memcmp(logical, again, sizeof(logical)) == 0);
    }
    return 0;
}

static int test_motor_map_and_sign(void)
{
    const uint8_t map[4] = {2U, 1U, 4U, 3U};
    const int8_t motor_sign[4] = {1, -1, 1, -1};
    const int32_t logical[4] = {100, -200, 300, -400};
    int32_t physical[4];

    wheel_map_motor_from_logical(map, motor_sign, logical, physical);
    CHECK(physical[0] == 200);  /* FR -> M1 with sign -1 */
    CHECK(physical[1] == 100);  /* FL -> M2 with sign +1 */
    CHECK(physical[2] == 400);  /* RR -> M3 with sign -1 */
    CHECK(physical[3] == 300);  /* RL -> M4 with sign +1 */

    stub_motion_reset_all();
    CHECK(motor_driver_init() == 0);
    wheel_map_apply_motor(map, motor_sign, logical);
    /* M1=TMR4 CH3/CH4, M2=TMR9 CH1/CH2, M3=TMR2 CH1/CH2,
     * M4=TMR1 CH1/CH2C (driven through C2DT). */
    CHECK(stub_tmr_channel_value(TMR4, TMR_SELECT_CHANNEL_3) == 200U);
    CHECK(stub_tmr_channel_value(TMR4, TMR_SELECT_CHANNEL_4) == 0U);
    CHECK(stub_tmr_channel_value(TMR9, TMR_SELECT_CHANNEL_1) == 100U);
    CHECK(stub_tmr_channel_value(TMR9, TMR_SELECT_CHANNEL_2) == 0U);
    CHECK(stub_tmr_channel_value(TMR2, TMR_SELECT_CHANNEL_1) == 400U);
    CHECK(stub_tmr_channel_value(TMR2, TMR_SELECT_CHANNEL_2) == 0U);
    CHECK(stub_tmr_channel_value(TMR1, TMR_SELECT_CHANNEL_1) == 300U);
    CHECK(stub_tmr_channel_value(TMR1, TMR_SELECT_CHANNEL_2) == 0U);

    /* Historical stop-wheel replacement: swap FL/FR changes M1/M2 only. */
    {
        const uint8_t swapped[4] = {2U, 1U, 3U, 4U};
        const int8_t signs[4] = {1, 1, 1, 1};
        const int32_t pulse[4] = {250, 0, 0, 0};
        wheel_map_apply_motor(swapped, signs, pulse);
        CHECK(stub_tmr_channel_value(TMR4, TMR_SELECT_CHANNEL_3) == 0U);
        CHECK(stub_tmr_channel_value(TMR4, TMR_SELECT_CHANNEL_4) == 0U);
        CHECK(stub_tmr_channel_value(TMR9, TMR_SELECT_CHANNEL_1) == 250U);
        CHECK(stub_tmr_channel_value(TMR9, TMR_SELECT_CHANNEL_2) == 0U);
        CHECK(stub_tmr_channel_value(TMR2, TMR_SELECT_CHANNEL_1) == 0U);
        CHECK(stub_tmr_channel_value(TMR2, TMR_SELECT_CHANNEL_2) == 0U);
        CHECK(stub_tmr_channel_value(TMR1, TMR_SELECT_CHANNEL_1) == 0U);
        CHECK(stub_tmr_channel_value(TMR1, TMR_SELECT_CHANNEL_2) == 0U);
    }
    return 0;
}

static int test_invalid_map_stops(void)
{
    const uint8_t dup[4] = {1U, 1U, 3U, 4U};
    const int8_t signs[4] = {1, 1, 1, 1};
    const int32_t logical[4] = {100, 100, 100, 100};
    int32_t physical[4];

    stub_motion_reset_all();
    CHECK(motor_driver_init() == 0);
    wheel_map_apply_motor(dup, signs, logical);
    CHECK(stub_tmr_channel_value(TMR4, TMR_SELECT_CHANNEL_3) == 0U);
    CHECK(stub_tmr_channel_value(TMR4, TMR_SELECT_CHANNEL_4) == 0U);
    CHECK(stub_tmr_channel_value(TMR9, TMR_SELECT_CHANNEL_1) == 0U);
    CHECK(stub_tmr_channel_value(TMR9, TMR_SELECT_CHANNEL_2) == 0U);
    CHECK(stub_tmr_channel_value(TMR2, TMR_SELECT_CHANNEL_1) == 0U);
    CHECK(stub_tmr_channel_value(TMR2, TMR_SELECT_CHANNEL_2) == 0U);
    CHECK(stub_tmr_channel_value(TMR1, TMR_SELECT_CHANNEL_1) == 0U);
    CHECK(stub_tmr_channel_value(TMR1, TMR_SELECT_CHANNEL_2) == 0U);

    wheel_map_motor_from_logical(dup, signs, logical, physical);
    CHECK(physical[0] == 0 && physical[1] == 0 &&
          physical[2] == 0 && physical[3] == 0);
    return 0;
}

int main(void)
{
    if (test_validity() != 0 ||
        test_encoder_map_and_sign() != 0 ||
        test_motor_map_and_sign() != 0 ||
        test_invalid_map_stops() != 0) {
        return 1;
    }
    printf("test_wheel_map PASS\n");
    return 0;
}
