/*
 * Course task 16 (motor) adaptation for the real course package.
 *
 * Mapping source: working iCar.bin firmware pin/channel analysis (2026-12-22)
 *   M1 / iCar id0: PD15 / PD14 -> TMR4_CH4 / TMR4_CH3 (TMR4_MUX)
 *   M2 / iCar id1: PE5  / PE6  -> TMR9_CH1 / TMR9_CH2 (TMR9_MUX)
 *   M3 / iCar id2: PA1  / PA0  -> TMR2_CH2 / TMR2_CH1 (default, no TMR2_MUX)
 *   M4 / iCar id3: PE10 / PE9  -> TMR1_CH2C / TMR1_CH1 (TMR1_MUX_11 + OEN)
 *
 * PB10/PB11 are not motor PWM pins (iCar uses them as headlight GPIO); the
 * older schematic-derived M2=TMR2_CH3/CH4 PB10/PB11 mapping is superseded.
 * See exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md for the comparison table.
 *
 * This code is compile-verified only.  It has NOT been run on the car.
 */
#ifndef COURSE_TASK4_MOTOR_H
#define COURSE_TASK4_MOTOR_H

#include <stdint.h>

#include "at32f403a_407.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_tmr.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 120 MHz / 2 / 4000 = 15 kHz, following the course comment. */
#define MOTOR_PWM_PERIOD          4000
#define MOTOR_MAX_PULSE           4000
#define MOTOR_DEAD_ZONE_PULSE     2000
#define MOTOR_PWM_NOMINAL_HZ      15000

typedef enum {
    MOTOR_ID_M1 = 0,
    MOTOR_ID_M2,
    MOTOR_ID_M3,
    MOTOR_ID_M4,
    MAX_MOTOR
} Motor_ID;

/*
 * Initialise clocks, GPIO alternate functions, remaps and four timers
 * (TMR1/2/4/9; TMR1 is the advanced timer and uses its main-output OEN).
 * Returns 0 on success.  On failure the outputs are left in the low/coast
 * state and a NG line is printed; the caller must not start a drive thread.
 */
int motor_init(void);

/*
 * Public command interface, kept close to the tutorial:
 *   command range: -4000 .. +4000 (pulse units, not percent)
 *   nonzero command is lifted by MOTOR_DEAD_ZONE_PULSE and saturated at
 *   +/-MOTOR_MAX_PULSE.
 *
 * Consequence: command 1 maps to pulse 2001 (about 50 % high time), command
 * 2000 maps to 4000 (100 %).  This is the tutorial's implied "dead-zone
 * lift"; it is a tentative algorithm and must be measured on the bench.
 */
void Motor_Set_Pwm(uint8_t motor_id, int16_t command);

/*
 * Bench-only raw pulse interface used by the encoder bring-up firmware.
 * pulse range: -4000 .. +4000, no dead-zone lift.
 */
void Motor_Set_Pulse(uint8_t motor_id, int16_t pulse);

/*
 * brake == 0: both H-bridge inputs low  -> AM2857 stop / Hi-Z (coast)
 * brake != 0: both H-bridge inputs high -> AM2857 brake
 * See the AM2857 truth table in the course material.
 */
void Motor_Stop(uint8_t brake);

/* Convert a public command to the pulse that Motor_Set_Pwm will use. */
int16_t Motor_Command_To_Pulse(int16_t command);

/* Print clocks, TMR read-back values, mapping and stop semantics. */
void Motor_Log_Config(void);

#ifdef __cplusplus
}
#endif

#endif /* COURSE_TASK4_MOTOR_H */
