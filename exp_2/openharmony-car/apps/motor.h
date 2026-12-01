#ifndef COURSE_MOTOR_H
#define COURSE_MOTOR_H

#include "course_common.h"

#define MOTOR_MAX_PULSE 4000
#define MOTOR_IGNORE_PULSE 2000

typedef enum {
    MOTOR_ID_M1,
    MOTOR_ID_M2,
    MOTOR_ID_M3,
    MOTOR_ID_M4,
    MAX_MOTOR
} Motor_ID;

void motor_init(void);
void Motor_Set_Pwm(uint8_t motor_id, int16_t speed);
void Motor_Stop(uint8_t brake);

#endif
