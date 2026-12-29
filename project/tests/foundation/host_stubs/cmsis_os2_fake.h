/*
 * cmsis_os2_fake.h - CMSIS-RTOS2 主机桩（tests/foundation 专用）
 *
 * 以真实 cmsis_os2.h 的字段与常量形状实现记录式假件：
 * osThreadNew/osMessageQueueNew/osMutexNew 记录创建顺序与属性，
 * 支持按序号注入失败（g_fake_fail_after）；其余 API 为最简实现。
 * 通过 -Ihost_stubs 优先于真实头文件被包含。
 */
#ifndef CMSIS_OS2_FAKE_H
#define CMSIS_OS2_FAKE_H

#include <stdint.h>

#define osWaitForever 0xFFFFFFFFu
#define osMutexPrioInherit 2u

typedef enum {
    osPriorityIdle = 0,
    osPriorityLow = 8,
    osPriorityBelowNormal = 16,
    osPriorityNormal = 24,
    osPriorityAboveNormal = 32,
    osPriorityHigh = 40,
    osPriorityRealtime = 48,
} osPriority_t;

typedef void (*osThreadFunc_t)(void *argument);
typedef void *osThreadId_t;
typedef void *osMessageQueueId_t;
typedef void *osMutexId_t;

typedef struct {
    const char *name;
    uint32_t attr_bits;
    void *cb_mem;
    uint32_t cb_size;
    void *stack_mem;
    uint32_t stack_size;
    osPriority_t priority;
    void *tz_module;
    uint32_t reserved;
} osThreadAttr_t;

typedef struct {
    const char *name;
    uint32_t attr_bits;
    void *cb_mem;
    uint32_t cb_size;
    void *mq_mem;
    uint32_t mq_size;
} osMessageQueueAttr_t;

typedef struct {
    const char *name;
    uint32_t attr_bits;
    void *cb_mem;
    uint32_t cb_size;
} osMutexAttr_t;

/* 记录式假件（实现于 cmsis_os2_fake.c） */
osThreadId_t osThreadNew(osThreadFunc_t func, void *argument,
                         const osThreadAttr_t *attr);
osMessageQueueId_t osMessageQueueNew(uint32_t msg_count, uint32_t msg_size,
                                     const osMessageQueueAttr_t *attr);
osMutexId_t osMutexNew(const osMutexAttr_t *attr);
uint32_t osMessageQueueGet(osMessageQueueId_t mq_id, void *msg_ptr,
                           uint8_t *msg_prio, uint32_t timeout);
uint32_t osDelayUntil(uint32_t ticks);
uint32_t osKernelGetTickFreq(void);
uint32_t osKernelGetTickCount(void);

/* 测试控制与记录导出 */
typedef enum { FAKE_OBJ_THREAD = 1, FAKE_OBJ_QUEUE = 2, FAKE_OBJ_MUTEX = 3 }
fake_obj_kind_t;

typedef struct {
    fake_obj_kind_t kind;
    const char *name;
    uint32_t stack_size;
    uint32_t msg_count;
    uint32_t msg_size;
    int priority;          /* 线程：osPriority_t 值；其他为 -1 */
    int has_static_mem;    /* stack_mem / mq_mem 是否非空 */
} fake_obj_record_t;

extern fake_obj_record_t g_fake_obj_log[64];
extern int g_fake_obj_count;
extern int g_fake_fail_after;   /* >0：第 N 次创建调用返回 NULL */

void fake_objs_reset(void);

#endif /* CMSIS_OS2_FAKE_H */
