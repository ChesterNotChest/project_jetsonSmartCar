/*
 * Logical FL/FR/RL/RR wheel mapping and independent sign application.
 */
#include "wheel_map.h"

#include <stdbool.h>
#include <stddef.h>

bool wheel_map_is_valid(const uint8_t wheel_map[4])
{
    uint8_t seen = 0U;
    uint8_t i;

    if (wheel_map == NULL) {
        return false;
    }
    for (i = 0U; i < 4U; i++) {
        uint8_t channel = wheel_map[i];
        if (channel < 1U || channel > 4U) {
            return false;
        }
        if ((seen & (uint8_t)(1U << (channel - 1U))) != 0U) {
            return false;
        }
        seen |= (uint8_t)(1U << (channel - 1U));
    }
    return seen == 0x0FU;
}

bool wheel_signs_valid(const int8_t signs[4])
{
    uint8_t i;

    if (signs == NULL) {
        return false;
    }
    for (i = 0U; i < 4U; i++) {
        if (signs[i] != 1 && signs[i] != -1) {
            return false;
        }
    }
    return true;
}

void wheel_map_encoder_to_logical(const uint8_t wheel_map[4],
                                  const int8_t encoder_sign[4],
                                  const int32_t physical[4],
                                  int32_t logical[4])
{
    uint8_t i;

    if (wheel_map == NULL || encoder_sign == NULL ||
        physical == NULL || logical == NULL ||
        !wheel_map_is_valid(wheel_map) || !wheel_signs_valid(encoder_sign)) {
        if (logical != NULL) {
            for (i = 0U; i < 4U; i++) {
                logical[i] = 0;
            }
        }
        return;
    }
    for (i = 0U; i < 4U; i++) {
        int32_t raw = physical[(uint8_t)(wheel_map[i] - 1U)];
        logical[i] = raw * (int32_t)encoder_sign[i];
    }
}

void wheel_map_motor_from_logical(const uint8_t wheel_map[4],
                                  const int8_t motor_sign[4],
                                  const int32_t logical[4],
                                  int32_t physical[4])
{
    uint8_t i;

    if (physical == NULL) {
        return;
    }
    for (i = 0U; i < 4U; i++) {
        physical[i] = 0;
    }
    if (wheel_map == NULL || motor_sign == NULL || logical == NULL ||
        !wheel_map_is_valid(wheel_map) || !wheel_signs_valid(motor_sign)) {
        return;
    }
    for (i = 0U; i < 4U; i++) {
        uint8_t channel = (uint8_t)(wheel_map[i] - 1U);
        physical[channel] = logical[i] * (int32_t)motor_sign[i];
    }
}

void wheel_map_apply_motor(const uint8_t wheel_map[4],
                           const int8_t motor_sign[4],
                           const int32_t logical[4])
{
    int32_t physical[4];
    uint8_t i;

    if (wheel_map == NULL || motor_sign == NULL || logical == NULL ||
        !wheel_map_is_valid(wheel_map) || !wheel_signs_valid(motor_sign)) {
        motor_driver_stop(false);
        return;
    }
    wheel_map_motor_from_logical(wheel_map, motor_sign, logical, physical);
    for (i = 0U; i < 4U; i++) {
        motor_driver_set_pulse(i, physical[i]);
    }
}
