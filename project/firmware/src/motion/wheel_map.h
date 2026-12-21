/*
 * Logical wheel map (FL/FR/RL/RR 0..3) <-> physical motor/encoder M1..M4,
 * with independent motor_sign and encoder_sign application.
 */
#ifndef ROUTE_CAR_MOTION_WHEEL_MAP_H
#define ROUTE_CAR_MOTION_WHEEL_MAP_H

#include <stdint.h>

#include "motor_driver.h"

#ifdef __cplusplus
extern "C" {
#endif

bool wheel_map_is_valid(const uint8_t wheel_map[4]);
bool wheel_signs_valid(const int8_t signs[4]);

/* Convert physical M1..M4 encoder raw counts to logical FL/FR/RL/RR signed
 * counts using wheel_map and encoder_sign. */
void wheel_map_encoder_to_logical(const uint8_t wheel_map[4],
                                  const int8_t encoder_sign[4],
                                  const int32_t physical[4],
                                  int32_t logical[4]);

/* Convert logical signed PWM requests to physical signed M-channel pulses
 * using wheel_map and motor_sign. out_physical is indexed M1..M4. */
void wheel_map_motor_from_logical(const uint8_t wheel_map[4],
                                  const int8_t motor_sign[4],
                                  const int32_t logical[4],
                                  int32_t physical[4]);

/* Apply logical pulses through wheel_map/motor_sign to the motor driver. */
void wheel_map_apply_motor(const uint8_t wheel_map[4],
                           const int8_t motor_sign[4],
                           const int32_t logical[4]);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_MOTION_WHEEL_MAP_H */
