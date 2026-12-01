#ifndef COURSE_COMMON_H
#define COURSE_COMMON_H

#include <stdint.h>
#include <stdio.h>
#include "cmsis_os2.h"
#include "ohos_init.h"
#include "at32f403a_407.h"

static inline void course_delay_ms(uint32_t milliseconds)
{
    uint32_t ticks = (uint32_t)(((uint64_t)milliseconds * osKernelGetTickFreq() + 999) / 1000);
    osDelay(ticks == 0 ? 1 : ticks);
}

static inline void course_start(osThreadFunc_t entry, const char *name)
{
    osThreadAttr_t attributes = {0};
    attributes.name = name;
    attributes.stack_size = 4096;
    attributes.priority = osPriorityNormal;
    printf("[%s] thread create %s\n", name,
        osThreadNew(entry, NULL, &attributes) == NULL ? "NG" : "OK");
}

#endif
