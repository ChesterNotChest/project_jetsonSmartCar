/*
 * Task 8 - thread management demo.
 *
 * Follows 04.OpenHarmony内核管理之线程管理.docx and exercises the management
 * APIs beyond creation: name/id, state, priority, stack size/space, yield,
 * suspend/resume, active count and terminate.  Waits are converted from the
 * document's 100-tick-per-second assumption to this board's 1000 Hz tick.
 */
#include "ohos_init.h"
#include "task8_common.h"

static volatile uint32_t g_worker_loops = 0U;

static void rtosv2_thread_worker(void *arg)
{
    Task8DelayMs(300U);
    printf("[Thread Test] worker started, id=%p, args=%s\r\n",
           (void *)osThreadGetId(), (const char *)arg);

    while (1)
    {
        g_worker_loops++;
        printf("[Thread Test] worker count: %lu\r\n",
               (unsigned long)g_worker_loops);
        Task8DelayMs(250U);
    }
}

void rtosv2_thread_main(void *arg)
{
    (void)arg;

    Task8PrintBanner("thread-management");
    printf("[Thread Test] controller id=%p, name=%s, priority=%d\r\n",
           (void *)osThreadGetId(), Task8ThreadName(osThreadGetId()),
           (int)osThreadGetPriority(osThreadGetId()));

    osThreadAttr_t attr = {
        .name = "task8_thread_worker",
        .attr_bits = 0U,
        .cb_mem = NULL,
        .cb_size = 0U,
        .stack_mem = NULL,
        .stack_size = 2048U,
        .priority = osPriorityNormal,
        .tz_module = 0,
        .reserved = 0U,
    };
    osThreadId_t worker = osThreadNew(
        (osThreadFunc_t)rtosv2_thread_worker, "This is a test thread.", &attr);
    if (worker == NULL)
    {
        printf("[Thread Test] osThreadNew(worker) failed.\r\n");
        return;
    }
    printf("[Thread Test] osThreadNew(worker) success, id=%p\r\n", (void *)worker);

    Task8DelayMs(500U);
    printf("[Thread Test] worker name=%s state=%s priority=%d\r\n",
           Task8ThreadName(worker), Task8ThreadStateName(osThreadGetState(worker)),
           (int)osThreadGetPriority(worker));
    printf("[Thread Test] worker stack size=%lu, free=%lu\r\n",
           (unsigned long)osThreadGetStackSize(worker),
           (unsigned long)osThreadGetStackSpace(worker));
    printf("[Thread Test] active threads=%lu\r\n",
           (unsigned long)osThreadGetCount());

    osStatus_t status = osThreadSuspend(worker);
    printf("[Thread Test] osThreadSuspend status=%d, state=%s\r\n",
           (int)status, Task8ThreadStateName(osThreadGetState(worker)));
    Task8DelayMs(300U);

    status = osThreadResume(worker);
    printf("[Thread Test] osThreadResume status=%d, state=%s\r\n",
           (int)status, Task8ThreadStateName(osThreadGetState(worker)));

    status = osThreadSetPriority(worker, osPriorityAboveNormal);
    printf("[Thread Test] osThreadSetPriority status=%d, priority=%d\r\n",
           (int)status, (int)osThreadGetPriority(worker));
    printf("[Thread Test] osThreadYield status=%d\r\n", (int)osThreadYield());

    Task8DelayMs(500U);
    status = osThreadTerminate(worker);
    printf("[Thread Test] osThreadTerminate status=%d\r\n", (int)status);
    printf("[Thread Test] active threads after terminate=%lu\r\n",
           (unsigned long)osThreadGetCount());
    printf("[Thread Test] thread-management demo done.\r\n");
}

static void ThreadTestTask(void)
{
    osThreadAttr_t attr = {
        .name = "rtosv2_thread_main",
        .attr_bits = 0U,
        .cb_mem = NULL,
        .cb_size = 0U,
        .stack_mem = NULL,
        .stack_size = 2048U,
        .priority = osPriorityNormal,
        .tz_module = 0,
        .reserved = 0U,
    };

    if (osThreadNew((osThreadFunc_t)rtosv2_thread_main, NULL, &attr) == NULL)
    {
        printf("[ThreadTestTask] Failed to create rtosv2_thread_main!\r\n");
    }
}

APP_FEATURE_INIT(ThreadTestTask);
