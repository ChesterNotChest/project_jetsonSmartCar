/*
 * Task 8 common helpers for the HIHOPE-HH-SLHSP104 (AT32F403A) course board.
 *
 * The course documents use a Hi3861 target with 100 ticks/s and therefore
 * express waits as "osDelay(100) == 1 s".  This board runs LiteOS-M at
 * 1000 ticks/s, so every wall-clock wait is converted through
 * osKernelGetTickFreq() instead of assuming a tick rate.
 */
#ifndef TASK8_COMMON_H
#define TASK8_COMMON_H

#include <stdint.h>
#include <stdio.h>

#include "cmsis_os2.h"

/* USART1 PA9/PA10, 115200 8N1, TX-only status console. */
#define TASK8_UART_LINE "uart=USART1 PA9/PA10 115200 8N1 tx-only"

static inline uint32_t Task8MsToTicks(uint32_t milliseconds)
{
    uint32_t frequency = osKernelGetTickFreq();

    if (frequency == 0U)
    {
        return milliseconds;
    }

    return (uint32_t)(((uint64_t)milliseconds * (uint64_t)frequency) / 1000ULL);
}

static inline void Task8DelayMs(uint32_t milliseconds)
{
    (void)osDelay(Task8MsToTicks(milliseconds));
}

static inline const char *Task8ThreadName(osThreadId_t thread_id)
{
    const char *name = osThreadGetName(thread_id);

    return (name != NULL) ? name : "(null)";
}

static inline const char *Task8ThreadStateName(osThreadState_t state)
{
    switch (state)
    {
        case osThreadInactive:
            return "INACTIVE";
        case osThreadReady:
            return "READY";
        case osThreadRunning:
            return "RUNNING";
        case osThreadBlocked:
            return "BLOCKED";
        case osThreadTerminated:
            return "TERMINATED";
        default:
            return "ERROR";
    }
}

static inline void Task8PrintBanner(const char *demo)
{
    printf("\r\n[TASK8] %s demo\r\n", demo);
    printf("[TASK8] %s\r\n", TASK8_UART_LINE);
    printf("[TASK8] tick_freq=%lu Hz\r\n", (unsigned long)osKernelGetTickFreq());
}

#endif /* TASK8_COMMON_H */
