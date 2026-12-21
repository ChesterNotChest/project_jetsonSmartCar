/*
 * route_car motor driver: TMR2/4/9 PWM with CCTRL channel validation.
 * Hardware M1..M4 mapping:
 *   M1 TMR2 CH1/CH2 PA0/PA1, M2 TMR2 CH3/CH4 PB10/PB11 (TMR2_MUX_10),
 *   M3 TMR4 CH3/CH4 PD14/PD15 (TMR4_MUX), M4 TMR9 CH1/CH2 PE5/PE6 (TMR9_MUX).
 */
#ifndef ROUTE_CAR_MOTION_MOTOR_DRIVER_H
#define ROUTE_CAR_MOTION_MOTOR_DRIVER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MOTOR_DRIVER_CHANNEL_COUNT 4U
#define MOTOR_DRIVER_PWM_PERIOD 4000U
#define MOTOR_DRIVER_PWM_MAX 4000U
#define MOTOR_DRIVER_CCTRL_TMR2 0x1111U
#define MOTOR_DRIVER_CCTRL_TMR4 0x1100U
#define MOTOR_DRIVER_CCTRL_TMR9 0x0011U

/* Initialise clocks/GPIO/remap/TMR2/4/9, park all channels low and verify
 * PR/DIV/TMREN plus CCTRL channel-enable masks. On failure all outputs are
 * parked and ready remains false; returns 0 on success, -1 on failure. */
int motor_driver_init(void);
bool motor_driver_ready(void);

/* Apply a raw signed pulse to physical channel 0..3 (M1..M4). Writes both
 * bridge inputs low before the active channel, so direction changes pass
 * through zero/coast. Magnitude is saturated to [0, MOTOR_DRIVER_PWM_MAX]. */
void motor_driver_set_pulse(uint8_t motor_channel, int32_t pulse);

/* Drive all four channels to the same raw pulse (diagnostic use only).
 * brake=false writes both inputs low (coast); brake=true writes both high
 * (brake, bench diagnostic only). Normal product stop is brake=false. */
void motor_driver_stop(bool brake);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_MOTION_MOTOR_DRIVER_H */
