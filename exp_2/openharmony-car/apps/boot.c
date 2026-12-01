#include "course_common.h"

static void BootTask(void *argument)
{
    (void)argument;
    uint32_t counter = 0;
    while (1) {
        printf("Hello OpenHarmony: AT32 car boot, alive=%lu, tick_hz=%lu\n",
            (unsigned long)counter++, (unsigned long)osKernelGetTickFreq());
        course_delay_ms(1000);
    }
}

static void BootEntry(void)
{
    course_start(BootTask, "car_boot");
}

APP_FEATURE_INIT(BootEntry);
