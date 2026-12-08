/*
 * Task 8 - mutex demo.
 *
 * Follows 02.OpenHarmony内核管理之互斥锁.docx: three threads increment one
 * shared counter while holding a mutex, so each printed value is unique and
 * monotonically increasing.  The main thread demonstrates osMutexGetOwner by
 * acquiring the mutex, then terminates the workers while it owns the lock so
 * that osMutexDelete cannot race with a worker's critical section.
 */
#include "ohos_init.h"
#include "task8_common.h"

static int g_test_value = 0;

void number_thread(void *arg)
{
    osMutexId_t *mid = (osMutexId_t *)arg;

    while (1)
    {
        if (osMutexAcquire(*mid, 100U) == osOK)
        {
            g_test_value++;
            if ((g_test_value % 2) == 0)
            {
                printf("[Mutex Test]%s gets an even value %d.\r\n",
                       Task8ThreadName(osThreadGetId()), g_test_value);
            }
            else
            {
                printf("[Mutex Test]%s gets an odd value %d.\r\n",
                       Task8ThreadName(osThreadGetId()), g_test_value);
            }
            (void)osMutexRelease(*mid);
            Task8DelayMs(100U);
        }
        else
        {
            printf("[Mutex Test]%s osMutexAcquire timeout.\r\n",
                   Task8ThreadName(osThreadGetId()));
            Task8DelayMs(10U);
        }
    }
}

osThreadId_t newThread(const char *name, osThreadFunc_t func, void *arg)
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
        printf("[Mutex Test]osThreadNew(%s) failed.\r\n", name);
    }
    else
    {
        printf("[Mutex Test]osThreadNew(%s) success, thread id: %p.\r\n",
               name, (void *)tid);
    }

    return tid;
}

void rtosv2_mutex_main(void *arg)
{
    (void)arg;

    Task8PrintBanner("mutex");

    osMutexAttr_t attr = {
        .name = "task8_mutex",
        .attr_bits = 0U,
        .cb_mem = NULL,
        .cb_size = 0U,
    };
    osMutexId_t mid = osMutexNew(&attr);
    if (mid == NULL)
    {
        printf("[Mutex Test]osMutexNew, create mutex failed.\r\n");
        return;
    }
    printf("[Mutex Test]osMutexNew, create mutex success.\r\n");

    osThreadId_t tid1 = newThread("Thread_1", number_thread, &mid);
    osThreadId_t tid2 = newThread("Thread_2", number_thread, &mid);
    osThreadId_t tid3 = newThread("Thread_3", number_thread, &mid);

    Task8DelayMs(700U);
    osStatus_t lock_status = osMutexAcquire(mid, 1000U);
    if (lock_status == osOK)
    {
        osThreadId_t owner = osMutexGetOwner(mid);
        printf("[Mutex Test]osMutexGetOwner, thread id: %p, thread name: %s.\r\n",
               (void *)owner,
               (owner != NULL) ? Task8ThreadName(owner) : "(null)");

        /* Stop all workers while the controller owns the mutex. */
        printf("[Mutex Test]terminate workers, status: %d/%d/%d.\r\n",
               (int)osThreadTerminate(tid1), (int)osThreadTerminate(tid2),
               (int)osThreadTerminate(tid3));
        (void)osMutexRelease(mid);
    }
    else
    {
        printf("[Mutex Test]controller osMutexAcquire failed: %d.\r\n",
               (int)lock_status);
        (void)osThreadTerminate(tid1);
        (void)osThreadTerminate(tid2);
        (void)osThreadTerminate(tid3);
    }

    Task8DelayMs(20U);
    printf("[Mutex Test]final shared value: %d.\r\n", g_test_value);
    printf("[Mutex Test]osMutexDelete, status: %d.\r\n", (int)osMutexDelete(mid));
    printf("[Mutex Test]mutex demo done.\r\n");
}

static void MutexTestTask(void)
{
    osThreadAttr_t attr = {
        .name = "rtosv2_mutex_main",
        .attr_bits = 0U,
        .cb_mem = NULL,
        .cb_size = 0U,
        .stack_mem = NULL,
        .stack_size = 1024U,
        .priority = osPriorityNormal,
        .tz_module = 0,
        .reserved = 0U,
    };

    if (osThreadNew((osThreadFunc_t)rtosv2_mutex_main, NULL, &attr) == NULL)
    {
        printf("[MutexTestTask] Failed to create rtosv2_mutex_main!\r\n");
    }
}

APP_FEATURE_INIT(MutexTestTask);
