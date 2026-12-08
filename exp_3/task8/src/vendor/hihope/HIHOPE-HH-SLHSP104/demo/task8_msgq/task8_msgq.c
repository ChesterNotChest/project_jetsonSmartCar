/*
 * Task 8 - message queue demo.
 *
 * Follows 05.OpenHarmony内核管理之消息队列.docx: three senders and two
 * receivers exchange a two-field message through a three-entry queue.  The
 * message is copied by osMessageQueuePut, so the stack-local message instance
 * can be reused safely.
 */
#include "ohos_init.h"
#include "task8_common.h"

#define QUEUE_SIZE 3U

typedef struct
{
    osThreadId_t tid;
    int count;
} message_entry;

static osMessageQueueId_t g_qid;
static volatile int g_stop;

void sender_thread(void *arg)
{
    (void)arg;
    int count = 0;

    while (!g_stop)
    {
        message_entry sentry;

        sentry.tid = osThreadGetId();
        sentry.count = count;
        printf("[Message Test] %s send %d to message queue.\r\n",
               Task8ThreadName(osThreadGetId()), count);

        osStatus_t status = osMessageQueuePut(
            g_qid, (const void *)&sentry, 0U, osWaitForever);
        if (status != osOK)
        {
            printf("[Message Test] %s osMessageQueuePut failed: %d.\r\n",
                   Task8ThreadName(osThreadGetId()), (int)status);
        }

        count++;
        Task8DelayMs(100U);
    }
}

void receiver_thread(void *arg)
{
    (void)arg;

    while (!g_stop)
    {
        message_entry rentry;
        osStatus_t status = osMessageQueueGet(
            g_qid, (void *)&rentry, NULL, osWaitForever);

        if (status == osOK)
        {
            printf("[Message Test] %s get %d from %s by message queue.\r\n",
                   Task8ThreadName(osThreadGetId()), rentry.count,
                   Task8ThreadName(rentry.tid));
        }
        else
        {
            printf("[Message Test] %s osMessageQueueGet failed: %d.\r\n",
                   Task8ThreadName(osThreadGetId()), (int)status);
        }

        Task8DelayMs(30U);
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
        printf("[Message Test] osThreadNew(%s) failed.\r\n", name);
    }
    else
    {
        printf("[Message Test] osThreadNew(%s) success, thread id: %p.\r\n",
               name, (void *)tid);
    }

    return tid;
}

void rtosv2_msgq_main(void *arg)
{
    (void)arg;

    Task8PrintBanner("message-queue");

    g_qid = osMessageQueueNew(
        QUEUE_SIZE, sizeof(message_entry), NULL);
    if (g_qid == NULL)
    {
        printf("[Message Test] osMessageQueueNew failed.\r\n");
        return;
    }
    printf("[Message Test] osMessageQueueNew success, qid=%p.\r\n", (void *)g_qid);

    osThreadId_t ctid1 = newThread("recevier1", receiver_thread, NULL);
    osThreadId_t ctid2 = newThread("recevier2", receiver_thread, NULL);
    osThreadId_t ptid1 = newThread("sender1", sender_thread, NULL);
    osThreadId_t ptid2 = newThread("sender2", sender_thread, NULL);
    osThreadId_t ptid3 = newThread("sender3", sender_thread, NULL);

    Task8DelayMs(1000U);

    uint32_t capacity = osMessageQueueGetCapacity(g_qid);
    uint32_t message_size = osMessageQueueGetMsgSize(g_qid);
    uint32_t count = osMessageQueueGetCount(g_qid);
    uint32_t space = osMessageQueueGetSpace(g_qid);
    printf("[Message Test] osMessageQueueGetCapacity, capacity: %lu.\r\n",
           (unsigned long)capacity);
    printf("[Message Test] osMessageQueueGetMsgSize, size: %lu.\r\n",
           (unsigned long)message_size);
    printf("[Message Test] osMessageQueueGetCount, count: %lu.\r\n",
           (unsigned long)count);
    printf("[Message Test] osMessageQueueGetSpace, space: %lu.\r\n",
           (unsigned long)space);

    Task8DelayMs(300U);

    g_stop = 1;
    printf("[Message Test] terminate receivers, status: %d/%d.\r\n",
           (int)osThreadTerminate(ctid1), (int)osThreadTerminate(ctid2));
    printf("[Message Test] terminate senders, status: %d/%d/%d.\r\n",
           (int)osThreadTerminate(ptid1), (int)osThreadTerminate(ptid2),
           (int)osThreadTerminate(ptid3));

    Task8DelayMs(20U);
    printf("[Message Test] final queue count=%lu, space=%lu.\r\n",
           (unsigned long)osMessageQueueGetCount(g_qid),
           (unsigned long)osMessageQueueGetSpace(g_qid));
    printf("[Message Test] osMessageQueueDelete, status: %d.\r\n",
           (int)osMessageQueueDelete(g_qid));
    printf("[Message Test] message-queue demo done.\r\n");
}

static void MessageTestTask(void)
{
    osThreadAttr_t attr = {
        .name = "rtosv2_msgq_main",
        .attr_bits = 0U,
        .cb_mem = NULL,
        .cb_size = 0U,
        .stack_mem = NULL,
        .stack_size = 1024U,
        .priority = osPriorityNormal,
        .tz_module = 0,
        .reserved = 0U,
    };

    if (osThreadNew((osThreadFunc_t)rtosv2_msgq_main, NULL, &attr) == NULL)
    {
        printf("[MessageTestTask] Failed to create rtosv2_msgq_main!\r\n");
    }
}

APP_FEATURE_INIT(MessageTestTask);
