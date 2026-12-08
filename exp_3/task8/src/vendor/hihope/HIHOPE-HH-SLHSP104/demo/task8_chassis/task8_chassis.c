/*
 * Task 8 - integrated smart-car chassis scheduler demo.
 *
 * The chassis controller uses the five kernel capabilities from this task
 * together:
 *   - message queue : command mailbox between producer and motor workers
 *   - semaphore     : two motor-drive slots (resource pool)
 *   - mutex         : protects the shared chassis state (speed/odometry/heading)
 *   - general wait  : osDelay/osDelayUntil for the 250 ms command cadence
 *   - thread mgmt   : named producer, two workers and a monitor, then an
 *                     orderly suspend-free terminate/delete sequence
 *
 * It is a host-side scheduling demonstration only: no motor GPIO is driven and
 * no hardware is accessed.
 */
#include "ohos_init.h"
#include "task8_common.h"

#define CHASSIS_QUEUE_SIZE 8U
#define CHASSIS_SLOT_COUNT 2U
#define CHASSIS_WORKER_COUNT 2U

typedef enum
{
    CHASSIS_CMD_FORWARD = 1,
    CHASSIS_CMD_BACKWARD,
    CHASSIS_CMD_TURN_LEFT,
    CHASSIS_CMD_TURN_RIGHT,
    CHASSIS_CMD_STOP
} chassis_cmd_t;

typedef struct
{
    uint8_t cmd;
    int16_t value;
    uint32_t seq;
} chassis_msg_t;

typedef struct
{
    int32_t left_speed;
    int32_t right_speed;
    uint32_t executed;
    uint32_t distance_cm;
    int32_t heading_deg;
} chassis_state_t;

static osMessageQueueId_t g_cmd_queue;
static osSemaphoreId_t g_slot_sem;
static osMutexId_t g_state_mutex;
static chassis_state_t g_state;
static volatile int g_stop;
static osThreadId_t g_producer;
static osThreadId_t g_workers[CHASSIS_WORKER_COUNT];
static osThreadId_t g_monitor;

static const char *ChassisCmdName(uint8_t cmd)
{
    switch (cmd)
    {
        case CHASSIS_CMD_FORWARD:
            return "FORWARD";
        case CHASSIS_CMD_BACKWARD:
            return "BACKWARD";
        case CHASSIS_CMD_TURN_LEFT:
            return "TURN_LEFT";
        case CHASSIS_CMD_TURN_RIGHT:
            return "TURN_RIGHT";
        case CHASSIS_CMD_STOP:
            return "STOP";
        default:
            return "UNKNOWN";
    }
}

static void ChassisApplyCommand(const chassis_msg_t *msg)
{
    switch (msg->cmd)
    {
        case CHASSIS_CMD_FORWARD:
            g_state.left_speed = msg->value;
            g_state.right_speed = msg->value;
            g_state.distance_cm += (uint32_t)(msg->value / 10);
            break;
        case CHASSIS_CMD_BACKWARD:
            g_state.left_speed = -(int32_t)msg->value;
            g_state.right_speed = -(int32_t)msg->value;
            g_state.distance_cm += (uint32_t)(msg->value / 10);
            break;
        case CHASSIS_CMD_TURN_LEFT:
            g_state.left_speed = -(int32_t)msg->value;
            g_state.right_speed = msg->value;
            g_state.heading_deg -= msg->value;
            break;
        case CHASSIS_CMD_TURN_RIGHT:
            g_state.left_speed = msg->value;
            g_state.right_speed = -(int32_t)msg->value;
            g_state.heading_deg += msg->value;
            break;
        case CHASSIS_CMD_STOP:
        default:
            g_state.left_speed = 0;
            g_state.right_speed = 0;
            break;
    }
}

static void ChassisWorker(void *arg)
{
    const char *name = (const char *)arg;

    while (!g_stop)
    {
        chassis_msg_t msg;
        osStatus_t status = osMessageQueueGet(
            g_cmd_queue, &msg, NULL, Task8MsToTicks(200U));

        if (status == osErrorTimeout)
        {
            continue;
        }
        if (status != osOK)
        {
            printf("[Chassis] %s queue get failed: %d.\r\n", name, (int)status);
            break;
        }

        status = osSemaphoreAcquire(
            g_slot_sem, Task8MsToTicks(500U));
        if (status != osOK)
        {
            printf("[Chassis] %s slot acquire failed: %d.\r\n", name, (int)status);
            continue;
        }

        status = osMutexAcquire(
            g_state_mutex, Task8MsToTicks(500U));
        if (status == osOK)
        {
            ChassisApplyCommand(&msg);
            g_state.executed++;
            printf("[Chassis] %s exec seq=%lu cmd=%s value=%d "
                   "speed=%ld/%ld odo=%lucm heading=%lddeg\r\n",
                   name, (unsigned long)msg.seq, ChassisCmdName(msg.cmd),
                   (int)msg.value, (long)g_state.left_speed,
                   (long)g_state.right_speed, (unsigned long)g_state.distance_cm,
                   (long)g_state.heading_deg);
            (void)osMutexRelease(g_state_mutex);
        }
        else
        {
            printf("[Chassis] %s state mutex failed: %d.\r\n", name, (int)status);
        }

        /* Simulated motor movement while holding one of the two slots. */
        Task8DelayMs(300U);
        (void)osSemaphoreRelease(g_slot_sem);
    }

    printf("[Chassis] %s worker exit.\r\n", name);
}

static void ChassisProducer(void *arg)
{
    (void)arg;

    static const chassis_msg_t commands[] = {
        {CHASSIS_CMD_FORWARD, 30, 1U},
        {CHASSIS_CMD_TURN_LEFT, 15, 2U},
        {CHASSIS_CMD_FORWARD, 30, 3U},
        {CHASSIS_CMD_TURN_RIGHT, 15, 4U},
        {CHASSIS_CMD_BACKWARD, 20, 5U},
        {CHASSIS_CMD_STOP, 0, 6U},
        {CHASSIS_CMD_FORWARD, 40, 7U},
        {CHASSIS_CMD_STOP, 0, 8U},
    };
    uint32_t next_tick = osKernelGetTickCount();

    printf("[Chassis] producer start, commands=%lu, period=%lums.\r\n",
           (unsigned long)(sizeof(commands) / sizeof(commands[0])), 250UL);

    for (uint32_t index = 0;
         index < (uint32_t)(sizeof(commands) / sizeof(commands[0])); index++)
    {
        printf("[Chassis] producer send seq=%lu cmd=%s value=%d.\r\n",
               (unsigned long)commands[index].seq,
               ChassisCmdName(commands[index].cmd), (int)commands[index].value);

        osStatus_t status = osMessageQueuePut(
            g_cmd_queue, &commands[index], 0U, Task8MsToTicks(500U));
        if (status != osOK)
        {
            printf("[Chassis] producer queue put failed: %d.\r\n", (int)status);
        }

        next_tick += Task8MsToTicks(250U);
        (void)osDelayUntil(next_tick);
    }

    printf("[Chassis] producer done.\r\n");
}

static void ChassisMonitor(void *arg)
{
    (void)arg;

    for (uint32_t round = 0; round < 8U && !g_stop; round++)
    {
        Task8DelayMs(500U);

        if (osMutexAcquire(g_state_mutex, Task8MsToTicks(200U)) == osOK)
        {
            printf("[Chassis] monitor t=%lu ticks executed=%lu "
                   "speed=%ld/%ld odo=%lucm heading=%lddeg "
                   "queue=%lu/%lu slots=%lu threads=%lu\r\n",
                   (unsigned long)osKernelGetTickCount(),
                   (unsigned long)g_state.executed, (long)g_state.left_speed,
                   (long)g_state.right_speed,
                   (unsigned long)g_state.distance_cm, (long)g_state.heading_deg,
                   (unsigned long)osMessageQueueGetCount(g_cmd_queue),
                   (unsigned long)osMessageQueueGetCapacity(g_cmd_queue),
                   (unsigned long)osSemaphoreGetCount(g_slot_sem),
                   (unsigned long)osThreadGetCount());
            (void)osMutexRelease(g_state_mutex);
        }
    }

    printf("[Chassis] monitor exit.\r\n");
}

static osThreadId_t ChassisCreateThread(
    const char *name, osThreadFunc_t func, void *arg)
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
        printf("[Chassis] osThreadNew(%s) failed.\r\n", name);
    }
    else
    {
        printf("[Chassis] osThreadNew(%s) success, id=%p.\r\n",
               name, (void *)tid);
    }

    return tid;
}

void rtosv2_chassis_main(void *arg)
{
    (void)arg;

    Task8PrintBanner("chassis-scheduler");

    g_state = (chassis_state_t){0};
    g_stop = 0;

    g_cmd_queue = osMessageQueueNew(
        CHASSIS_QUEUE_SIZE, sizeof(chassis_msg_t), NULL);
    g_slot_sem = osSemaphoreNew(CHASSIS_SLOT_COUNT, CHASSIS_SLOT_COUNT, NULL);
    g_state_mutex = osMutexNew(NULL);

    if (g_cmd_queue == NULL || g_slot_sem == NULL || g_state_mutex == NULL)
    {
        printf("[Chassis] kernel object creation failed: queue=%p sem=%p mutex=%p\r\n",
               (void *)g_cmd_queue, (void *)g_slot_sem, (void *)g_state_mutex);
        return;
    }
    printf("[Chassis] queue capacity=%lu, msg_size=%lu, slots=%lu.\r\n",
           (unsigned long)osMessageQueueGetCapacity(g_cmd_queue),
           (unsigned long)osMessageQueueGetMsgSize(g_cmd_queue),
           (unsigned long)osSemaphoreGetCount(g_slot_sem));

    g_producer = ChassisCreateThread("chassis_producer", ChassisProducer, NULL);
    g_workers[0] = ChassisCreateThread("chassis_worker1", ChassisWorker,
                                       (void *)"chassis_worker1");
    g_workers[1] = ChassisCreateThread("chassis_worker2", ChassisWorker,
                                       (void *)"chassis_worker2");
    g_monitor = ChassisCreateThread("chassis_monitor", ChassisMonitor, NULL);

    Task8DelayMs(4000U);
    g_stop = 1;
    printf("[Chassis] stop requested, draining workers.\r\n");
    Task8DelayMs(700U);

    printf("[Chassis] terminate monitor=%d, workers=%d/%d, producer=%d.\r\n",
           (int)osThreadTerminate(g_monitor),
           (int)osThreadTerminate(g_workers[0]),
           (int)osThreadTerminate(g_workers[1]),
           (int)osThreadTerminate(g_producer));

    Task8DelayMs(50U);
    if (osMutexAcquire(g_state_mutex, Task8MsToTicks(500U)) == osOK)
    {
        printf("[Chassis] summary executed=%lu speed=%ld/%ld "
               "odo=%lucm heading=%lddeg queue=%lu/%lu slots=%lu.\r\n",
               (unsigned long)g_state.executed, (long)g_state.left_speed,
               (long)g_state.right_speed, (unsigned long)g_state.distance_cm,
               (long)g_state.heading_deg,
               (unsigned long)osMessageQueueGetCount(g_cmd_queue),
               (unsigned long)osMessageQueueGetCapacity(g_cmd_queue),
               (unsigned long)osSemaphoreGetCount(g_slot_sem));
        (void)osMutexRelease(g_state_mutex);
    }

    printf("[Chassis] delete queue=%d, semaphore=%d, mutex=%d.\r\n",
           (int)osMessageQueueDelete(g_cmd_queue),
           (int)osSemaphoreDelete(g_slot_sem),
           (int)osMutexDelete(g_state_mutex));
    printf("[Chassis] chassis-scheduler demo done.\r\n");
}

static void ChassisTestTask(void)
{
    osThreadAttr_t attr = {
        .name = "rtosv2_chassis_main",
        .attr_bits = 0U,
        .cb_mem = NULL,
        .cb_size = 0U,
        .stack_mem = NULL,
        .stack_size = 2048U,
        .priority = osPriorityNormal,
        .tz_module = 0,
        .reserved = 0U,
    };

    if (osThreadNew((osThreadFunc_t)rtosv2_chassis_main, NULL, &attr) == NULL)
    {
        printf("[ChassisTestTask] Failed to create rtosv2_chassis_main!\r\n");
    }
}

APP_FEATURE_INIT(ChassisTestTask);
