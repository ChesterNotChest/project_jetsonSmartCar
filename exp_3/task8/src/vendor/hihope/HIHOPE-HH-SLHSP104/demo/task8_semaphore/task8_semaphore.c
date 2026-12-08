/*
 * Task 8 - semaphore demo.
 *
 * Follows 06.OpenHarmony内核管理之信号量.docx: seven workers share four
 * machine tokens, so at most four workers hold a token at the same time.
 *
 * The course sample copies each generated thread name with malloc() and never
 * frees it.  This implementation uses a static name table instead, which keeps
 * the thread names valid for the whole run without leaking heap blocks.
 */
#include "ohos_init.h"
#include "task8_common.h"

#define WORKER_NUMBER 7
#define MACHINE_NUMBER 4

static osSemaphoreId_t g_sem_machine;
static osThreadId_t g_workers[WORKER_NUMBER];
static char g_worker_names[WORKER_NUMBER][16];
static volatile int g_stop;

void worker_thread(void *arg)
{
    (void)arg;

    while (!g_stop)
    {
        osStatus_t status = osSemaphoreAcquire(g_sem_machine, osWaitForever);
        if (status != osOK)
        {
            printf("[Semp Test] %s acquire failed: %d.\r\n",
                   Task8ThreadName(osThreadGetId()), (int)status);
            Task8DelayMs(100U);
            continue;
        }

        printf("%s GOT a machine! tokens=%lu\r\n",
               Task8ThreadName(osThreadGetId()),
               (unsigned long)osSemaphoreGetCount(g_sem_machine));
        Task8DelayMs(800U);
        printf("%s RETURN a machine!\r\n", Task8ThreadName(osThreadGetId()));
        (void)osSemaphoreRelease(g_sem_machine);
        Task8DelayMs(100U);
    }

    printf("[Semp Test] %s exit.\r\n", Task8ThreadName(osThreadGetId()));
}

static osThreadId_t newThread(const char *name, osThreadFunc_t func, void *arg)
{
    osThreadAttr_t attr = {
        .name = name,
        .attr_bits = 0U,
        .cb_mem = NULL,
        .cb_size = 0U,
        .stack_mem = NULL,
        .stack_size = 2048U,
        .priority = osPriorityNormal,
        .tz_module = 0,
        .reserved = 0U,
    };
    osThreadId_t tid = osThreadNew(func, arg, &attr);

    if (tid == NULL)
    {
        printf("[Semp Test] osThreadNew(%s) failed.\r\n", name);
    }
    else
    {
        printf("[Semp Test] osThreadNew(%s) success, thread id: %p.\r\n",
               name, (void *)tid);
    }

    return tid;
}

void rtosv2_semp_main(void *arg)
{
    (void)arg;

    Task8PrintBanner("semaphore");
    Task8DelayMs(500U);

    g_sem_machine = osSemaphoreNew(MACHINE_NUMBER, MACHINE_NUMBER, NULL);
    if (g_sem_machine == NULL)
    {
        printf("[Semp Test] osSemaphoreNew failed.\r\n");
        return;
    }
    printf("[Semp Test] osSemaphoreNew(%d, %d) success, tokens=%lu.\r\n",
           MACHINE_NUMBER, MACHINE_NUMBER,
           (unsigned long)osSemaphoreGetCount(g_sem_machine));

    for (int index = 0; index < WORKER_NUMBER; index++)
    {
        (void)snprintf(g_worker_names[index], sizeof(g_worker_names[index]),
                       "worker%d", index);
        g_workers[index] = newThread(
            g_worker_names[index], worker_thread, NULL);
        Task8DelayMs(100U);
    }

    Task8DelayMs(3000U);

    printf("[Semp Test] active threads=%lu, machine tokens=%lu.\r\n",
           (unsigned long)osThreadGetCount(),
           (unsigned long)osSemaphoreGetCount(g_sem_machine));

    g_stop = 1;
    for (int index = 0; index < WORKER_NUMBER; index++)
    {
        if (g_workers[index] != NULL)
        {
            (void)osThreadTerminate(g_workers[index]);
        }
    }

    Task8DelayMs(20U);
    printf("[Semp Test] osSemaphoreGetCount after terminate: %lu.\r\n",
           (unsigned long)osSemaphoreGetCount(g_sem_machine));
    printf("[Semp Test] osSemaphoreDelete, status: %d.\r\n",
           (int)osSemaphoreDelete(g_sem_machine));
    printf("[Semp Test] semaphore demo done.\r\n");
}

static void SempTestTask(void)
{
    osThreadAttr_t attr = {
        .name = "rtosv2_semp_main",
        .attr_bits = 0U,
        .cb_mem = NULL,
        .cb_size = 0U,
        .stack_mem = NULL,
        .stack_size = 2048U,
        .priority = osPriorityNormal,
        .tz_module = 0,
        .reserved = 0U,
    };

    if (osThreadNew((osThreadFunc_t)rtosv2_semp_main, NULL, &attr) == NULL)
    {
        printf("[SempTestTask] Failed to create rtosv2_semp_main!\r\n");
    }
}

APP_FEATURE_INIT(SempTestTask);
