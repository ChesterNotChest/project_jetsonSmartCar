#ifndef ROUTE_CAR_PROTOCOL_TEST_CMSIS_OS2_H
#define ROUTE_CAR_PROTOCOL_TEST_CMSIS_OS2_H

#include <stddef.h>
#include <stdint.h>

typedef void *osThreadId_t;
typedef void *osMessageQueueId_t;
typedef void *osMutexId_t;
typedef void (*osThreadFunc_t)(void *argument);

typedef enum {
    osOK = 0,
    osError = -1,
    osErrorTimeout = -2,
    osErrorResource = -3,
    osErrorParameter = -4,
} osStatus_t;

typedef enum {
    osKernelInactive = 0,
    osKernelReady = 1,
    osKernelRunning = 2,
    osKernelLocked = 3,
    osKernelSuspend = 4,
} osKernelState_t;

typedef enum {
    osPriorityNormal = 24,
    osPriorityAboveNormal = 32,
} osPriority_t;

#define osWaitForever 0xFFFFFFFFU

osKernelState_t osKernelGetState(void);
uint32_t osKernelGetTickCount(void);
uint32_t osKernelGetTickFreq(void);
osStatus_t osDelay(uint32_t ticks);
osMessageQueueId_t osMessageQueueNew(uint32_t msg_count, uint32_t msg_size,
                                     const void *attr);
osStatus_t osMessageQueuePut(osMessageQueueId_t mq_id, const void *msg_ptr,
                             uint8_t msg_prio, uint32_t timeout);
osStatus_t osMessageQueueGet(osMessageQueueId_t mq_id, void *msg_ptr,
                             uint8_t *msg_prio, uint32_t timeout);
osMutexId_t osMutexNew(const void *attr);
osStatus_t osMutexAcquire(osMutexId_t mutex_id, uint32_t timeout);
osStatus_t osMutexRelease(osMutexId_t mutex_id);

#endif
