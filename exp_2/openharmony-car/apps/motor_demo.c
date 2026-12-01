#include "motor.h"

static void MOTOR_Task(void *argument)
{
    (void)argument;
    int16_t speed = 0;
    while (1) {
        speed = speed >= 2000 ? 0 : speed + 1;
        Motor_Set_Pwm(MOTOR_ID_M1, speed);
        Motor_Set_Pwm(MOTOR_ID_M2, speed);
        Motor_Set_Pwm(MOTOR_ID_M3, -speed);
        Motor_Set_Pwm(MOTOR_ID_M4, -speed);
        course_delay_ms(50);
    }
}

static void ExampleEntry(void)
{
    printf("COMPILE TRIAL: motor pin/channel mapping not accepted on hardware\n");
    motor_init();
    course_start(MOTOR_Task, "MOTOR_Task");
}

APP_FEATURE_INIT(ExampleEntry);
