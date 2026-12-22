#ifndef __MOTOR_H__
#define __MOTOR_H__
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>
#include "cmsis_os2.h"
#include "ohos_init.h"
#include "at32f403a_407_clock.h"
#include "at32f403a_407.h"
#include "at32f403a_407_gpio.h"
/* iCar-verified motor channel mapping (2026-12-22):
 * M1 -> TMR4 CH4/CH3 (PD15/PD14)
 * M2 -> TMR2 CH2/CH1 (PA1/PA0)
 * M3 -> TMR1 CH2C/CH1 (PE10/PE9)  (TMR1 main-output OEN)
 * M4 -> TMR9 CH1/CH2 (PE5/PE6)
 * PB10/PB11 are not motor pins (headlight GPIO on iCar.bin). */
#define MOTOR_SUNRISE_IGNORE_PULSE (2000)
#define MOTOR_IGNORE_PULSE (2000)
#define MOTOR_MAX_PULSE (4000)
#define MOTOR_FREQ_DIVIDE (0)
typedef enum {
MOTOR_ID_M1 = 0,
MOTOR_ID_M2,
MOTOR_ID_M3,
MOTOR_ID_M4,
MAX_MOTOR
} Motor_ID;
typedef struct {
/**
*@ index 电机索引编号 [0 - 3]
*@ speed 电机转速 [-100 - 100]
*/
void (*speed_ctrl)(uint8_t index, int16_t speed);
}Motor_Handler;
/******************function**************/
void motor_init(void);
void Motor_Set_Pwm(uint8_t id, int16_t speed);
void Motor_Stop(uint8_t brake);
#endif
