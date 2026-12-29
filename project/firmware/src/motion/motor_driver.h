/*
 * route_car motor driver: TMR1/2/4/9 PWM with CCTRL channel validation.
 * Physical M1..M4 (iCar id0..id3) mapping:
 *   M1/id0 TMR4 CH3/CH4 PD14/PD15 (TMR4_MUX, CCTRL 0x3300),
 *   M2/id1 TMR9 CH1/CH2 PE5/PE6   (TMR9_MUX, CCTRL 0x0033),
 *   M3/id2 TMR2 CH1/CH2 PA0/PA1   (default mapping, CCTRL 0x0033),
 *   M4/id3 TMR1 CH1 + CH2C complementary PE9/PE10
 *           (TMR1_MUX_11, advanced timer main output OEN=1, CCTRL 0x00C3).
 * CCTRL masks include channel-enable and active-low polarity bits.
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
#define MOTOR_DRIVER_CCTRL_TMR1 0x00C3U
#define MOTOR_DRIVER_CCTRL_TMR2 0x0033U
#define MOTOR_DRIVER_CCTRL_TMR4 0x3300U
#define MOTOR_DRIVER_CCTRL_TMR9 0x0033U

/* Initialise clocks/GPIO/remap/TMR1/2/4/9, park all channels low and verify
 * PR/DIV/TMREN plus CCTRL channel-enable/polarity masks. TMR1 is an advanced
 * timer: its main output OEN bit is enabled and verified; TMR2/4/9 are
 * general-purpose timers and never use OEN. On failure all outputs are parked
 * and ready remains false; returns 0 on success, -1 on failure. */
int motor_driver_init(void);
bool motor_driver_ready(void);

/* Apply a raw signed pulse to physical channel 0..3 (M1..M4 / iCar id0..3).
 * Writes both bridge inputs low before the active channel, so direction
 * changes pass through zero/coast. M4 drives TMR1_CCR2 (C2DT), which controls
 * PE10 as the CH2C complementary output. Magnitude is saturated to
 * [0, MOTOR_DRIVER_PWM_MAX]. */
void motor_driver_set_pulse(uint8_t motor_channel, int32_t pulse);

/* Drive all four channels to the same raw pulse (diagnostic use only).
 * brake=false writes both inputs low (coast); brake=true writes both high
 * (brake, bench diagnostic only). Normal product stop is brake=false. */
void motor_driver_stop(bool brake);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_MOTION_MOTOR_DRIVER_H */
