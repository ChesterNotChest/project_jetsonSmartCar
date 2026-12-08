/*
 * Course task 16 demo thread.
 *
 * Behaviour follows the tutorial: M1/M2 positive, M3/M4 negative, command
 * ramps 0..2000 and resets, one step every 50 ms.
 *
 * The public command has a 2000-count dead-zone lift, so the first nonzero
 * step is already about 50 % high time.  This is a tentative interpretation
 * of the missing Motor_Ignore_Dead_Zone() function and MUST be measured with
 * the wheels lifted before the car is allowed to drive on the ground.
 */
#include "motor.h"

#include <stdio.h>

#include "cmsis_os2.h"
#include "ohos_init.h"

#define MOTOR_DEMO_PERIOD_MS       50
#define MOTOR_DEMO_MAX_COMMAND     2000
#define MOTOR_DEMO_LOG_EVERY       100
#define MOTOR_DEMO_THREAD_STACK    2048

static uint32_t motor_delay_ticks(uint32_t milliseconds)
{
    uint32_t tick_hz = osKernelGetTickFreq();
    uint32_t ticks;

    if (tick_hz == 0) {
        return milliseconds;
    }
    ticks = (uint32_t)(((uint64_t)milliseconds * tick_hz + 999u) / 1000u);
    return (ticks == 0) ? 1u : ticks;
}

static void MOTOR_Task(void *argument)
{
    int16_t command = 0;
    uint32_t delay_ticks;
    uint32_t tick_hz;

    (void)argument;
    tick_hz = osKernelGetTickFreq();
    delay_ticks = motor_delay_ticks(MOTOR_DEMO_PERIOD_MS);
    printf("[MOTOR] tick_hz=%lu, %ums=%lu ticks, step=%d, max=%d\n",
           (unsigned long)tick_hz, MOTOR_DEMO_PERIOD_MS,
           (unsigned long)delay_ticks, 1, MOTOR_DEMO_MAX_COMMAND);

    for (;;) {
        uint32_t before;
        uint32_t after;
        uint32_t elapsed;
        int16_t pulse;

        Motor_Set_Pwm(MOTOR_ID_M1, command);
        Motor_Set_Pwm(MOTOR_ID_M2, command);
        Motor_Set_Pwm(MOTOR_ID_M3, (int16_t)(-command));
        Motor_Set_Pwm(MOTOR_ID_M4, (int16_t)(-command));

        before = osKernelGetTickCount();
        osDelay(delay_ticks);
        after = osKernelGetTickCount();
        elapsed = after - before;

        pulse = Motor_Command_To_Pulse(command);
        if (command == 0 || (command % MOTOR_DEMO_LOG_EVERY) == 0) {
            printf("[MOTOR] cmd=%d pulse=%d (+M1/M2, -M3/M4) "
                   "elapsed_ticks=%lu\n",
                   command, pulse, (unsigned long)elapsed);
        }

        command++;
        if (command > MOTOR_DEMO_MAX_COMMAND) {
            command = 0;
            printf("[MOTOR] reset to 0\n");
        }
    }
}

static void MotorEntry(void)
{
    osThreadAttr_t attr = {0};

    printf("[MOTOR] course task4 motor demo; schematic mapping; "
           "compile-verified only\n");
    if (motor_init() != 0) {
        printf("[MOTOR] motor_init NG; no thread created, outputs stopped\n");
        return;
    }
    Motor_Log_Config();

    attr.name = "MOTOR_Task";
    attr.stack_size = MOTOR_DEMO_THREAD_STACK;
    attr.priority = osPriorityNormal;
    if (osThreadNew(MOTOR_Task, NULL, &attr) == NULL) {
        printf("[MOTOR] create MOTOR_Task NG; brake\n");
        Motor_Stop(1);
    } else {
        printf("[MOTOR] create MOTOR_Task OK\n");
    }
}

SYS_RUN(MotorEntry);
