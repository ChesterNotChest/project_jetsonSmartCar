/*
 * Course task 17 encoder demo.
 *
 * Default delivered behaviour (COURSE_ENCODER_DRIVE_PULSE=0):
 *   - motors are left in coast so the wheels can be turned by hand;
 *   - one sample per second;
 *   - raw 32-bit deltas, actual elapsed ticks, actual tick frequency and a
 *     non-truncated milli-r/s value using 56*11*2 = 1232 counts/output-rev.
 *
 * Encoder M1..M4 use the working route_car pin mapping (project encoder.c):
 * M1 PB14/PB15 EXINT14, M2 PB8/PB9 EXINT8, M3 PA2/PA3 EXINT2,
 * M4 PB0/PB1 EXINT0.  No hardware was operated when this file was compiled.
 */
#include "bsp_encoder.h"
#include "encoder_demo_config.h"
#include "motor.h"

#include <stdio.h>

#include "cmsis_os2.h"
#include "ohos_init.h"

#define ENCODER_THREAD_STACK 4096

static uint32_t encoder_delay_ticks(uint32_t milliseconds)
{
    uint32_t tick_hz = osKernelGetTickFreq();
    uint32_t ticks;

    if (tick_hz == 0) {
        return milliseconds;
    }
    ticks = (uint32_t)(((uint64_t)milliseconds * tick_hz + 999u) / 1000u);
    return (ticks == 0) ? 1u : ticks;
}

static int32_t encoder_milli_rps(int32_t delta, uint32_t elapsed_ticks,
                                 uint32_t tick_hz)
{
    int64_t numerator;
    int64_t denominator;

    if (elapsed_ticks == 0 || tick_hz == 0) {
        return 0;
    }
    numerator = (int64_t)delta * (int64_t)tick_hz * 1000;
    denominator = (int64_t)ENCODER_COUNTS_PER_OUTPUT_REV *
                  (int64_t)elapsed_ticks;
    return (int32_t)(numerator / denominator);
}

#if COURSE_ENCODER_DYNAMIC_DUTY
static const int16_t g_duty_steps[] = {400, 800, 1200, 800, 400, 0};
static uint8_t g_duty_index;

static void encoder_apply_dynamic_duty(void)
{
    int16_t pulse = g_duty_steps[g_duty_index];
    uint8_t i;

    g_duty_index = (uint8_t)((g_duty_index + 1) %
                             (sizeof(g_duty_steps) / sizeof(g_duty_steps[0])));
    for (i = 0; i < ENCODER_MAX; i++) {
        Motor_Set_Pulse(i, pulse);
    }
}
#endif

static void EncoderTask(void *argument)
{
    uint32_t tick_hz;
    uint32_t delay_ticks;
    uint32_t previous_tick;

    (void)argument;
    tick_hz = osKernelGetTickFreq();
    delay_ticks = encoder_delay_ticks(COURSE_ENCODER_SAMPLE_MS);
    previous_tick = osKernelGetTickCount();
    printf("[ENCODER] tick_hz=%lu, sample=%ums=%lu ticks, counts/rev=%d\n",
           (unsigned long)tick_hz, COURSE_ENCODER_SAMPLE_MS,
           (unsigned long)delay_ticks, ENCODER_COUNTS_PER_OUTPUT_REV);

    for (;;) {
        int32_t counts[ENCODER_MAX];
        int32_t milli[ENCODER_MAX];
        uint32_t now;
        uint32_t elapsed_ticks;
        uint32_t elapsed_ms;
        uint8_t i;

        osDelay(delay_ticks);
        now = osKernelGetTickCount();
        encoder_read_and_clear(counts);
        elapsed_ticks = now - previous_tick;
        previous_tick = now;

        if (elapsed_ticks == 0 || tick_hz == 0) {
            printf("[ENCODER] invalid period: elapsed_ticks=%lu tick_hz=%lu\n",
                   (unsigned long)elapsed_ticks, (unsigned long)tick_hz);
            continue;
        }
        elapsed_ms = (uint32_t)(((uint64_t)elapsed_ticks * 1000u) / tick_hz);
        for (i = 0; i < ENCODER_MAX; i++) {
            milli[i] = encoder_milli_rps(counts[i], elapsed_ticks, tick_hz);
        }

        printf("[ENCODER] raw=%ld,%ld,%ld,%ld elapsed_ticks=%lu "
               "elapsed_ms=%lu tick_hz=%lu\n",
               (long)counts[0], (long)counts[1], (long)counts[2],
               (long)counts[3], (unsigned long)elapsed_ticks,
               (unsigned long)elapsed_ms, (unsigned long)tick_hz);
        printf("[ENCODER] rps_milli=%ld,%ld,%ld,%ld (1/1000 r/s)\n",
               (long)milli[0], (long)milli[1], (long)milli[2], (long)milli[3]);

#if COURSE_ENCODER_DYNAMIC_DUTY
        encoder_apply_dynamic_duty();
#endif
    }
}

static void EncoderEntry(void)
{
    osThreadAttr_t attr = {0};

    printf("[ENCODER] course task4 encoder demo; route_car project pin "
           "mapping; compile-verified only\n");
    printf("[ENCODER] WARNING: bench only; lift wheels and limit current "
           "before enabling drive\n");

    if (encoder_init() != 0) {
        printf("[ENCODER] encoder_init NG; no thread created\n");
        return;
    }
    if (motor_init() != 0) {
        printf("[ENCODER] motor_init NG; no thread created, outputs stopped\n");
        return;
    }

    printf("[ENCODER] mode: %s\n",
           (COURSE_ENCODER_DRIVE_PULSE > 0) ?
           "low raw duty (bench only)" :
           "motors coast, rotate wheels by hand");
#if COURSE_ENCODER_DRIVE_PULSE > 0
    Motor_Set_Pulse(MOTOR_ID_M1, COURSE_ENCODER_DRIVE_PULSE);
    Motor_Set_Pulse(MOTOR_ID_M2, COURSE_ENCODER_DRIVE_PULSE);
    Motor_Set_Pulse(MOTOR_ID_M3, COURSE_ENCODER_DRIVE_PULSE);
    Motor_Set_Pulse(MOTOR_ID_M4, COURSE_ENCODER_DRIVE_PULSE);
#else
    Motor_Stop(0); /* both inputs low: AM2857 stop / Hi-Z */
#endif

    encoder_log_config();
    Motor_Log_Config();

    attr.name = "EncoderTask";
    attr.stack_size = ENCODER_THREAD_STACK;
    attr.priority = osPriorityNormal;
    if (osThreadNew(EncoderTask, NULL, &attr) == NULL) {
        printf("[ENCODER] create EncoderTask NG; brake\n");
        Motor_Stop(1);
    } else {
        printf("[ENCODER] create EncoderTask OK\n");
    }
}

APP_FEATURE_INIT(EncoderEntry);
