/*
 * Task 8 - general wait demo (osDelay / osDelayUntil).
 *
 * Behaviour follows 03.OpenHarmony内核管理之通用等待功能.docx, adapted to the
 * AT32F403A board's 1000 Hz kernel tick: waits are expressed as one second via
 * osKernelGetTickFreq() instead of the course's fixed 100 ticks.
 */
#include "ohos_init.h"
#include "task8_common.h"

void rtosv2_delay_main(void *arg)
{
    (void)arg;

    Task8PrintBanner("general-wait");
    printf("[Delay Test] number of kernel ticks per second: %lu.\r\n",
           (unsigned long)osKernelGetTickFreq());
    printf("[Delay Test] Current system tick: %lu.\r\n",
           (unsigned long)osKernelGetTickCount());

    /* osDelay: one second expressed in this kernel's ticks. */
    uint32_t before = osKernelGetTickCount();
    osStatus_t status = osDelay(osKernelGetTickFreq());
    uint32_t after = osKernelGetTickCount();
    printf("[Delay Test] osDelay(%lu), status: %d, elapsed: %lu ticks.\r\n",
           (unsigned long)osKernelGetTickFreq(), (int)status,
           (unsigned long)(after - before));

    /* osDelayUntil: wait until an absolute tick one second in the future. */
    uint32_t target = osKernelGetTickCount() + osKernelGetTickFreq();
    before = osKernelGetTickCount();
    status = osDelayUntil(target);
    after = osKernelGetTickCount();
    printf("[Delay Test] osDelayUntil(%lu), status: %d, elapsed: %lu ticks.\r\n",
           (unsigned long)target, (int)status,
           (unsigned long)(after - before));
    printf("[Delay Test] Current system tick: %lu.\r\n",
           (unsigned long)osKernelGetTickCount());
    printf("[Delay Test] general-wait demo done.\r\n");
}

static void DelayTestTask(void)
{
    osThreadAttr_t attr = {
        .name = "rtosv2_delay_main",
        .attr_bits = 0U,
        .cb_mem = NULL,
        .cb_size = 0U,
        .stack_mem = NULL,
        .stack_size = 2048U,
        .priority = osPriorityNormal,
        .tz_module = 0,
        .reserved = 0U,
    };

    if (osThreadNew((osThreadFunc_t)rtosv2_delay_main, NULL, &attr) == NULL)
    {
        printf("[DelayTestTask] Failed to create rtosv2_delay_main!\r\n");
    }
}

APP_FEATURE_INIT(DelayTestTask);
