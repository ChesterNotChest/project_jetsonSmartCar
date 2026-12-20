/* cmsis_os2_fake.c - CMSIS-RTOS2 主机桩实现 */
#include <stddef.h>
#include "cmsis_os2_fake.h"

fake_obj_record_t g_fake_obj_log[64];
int g_fake_obj_count;
int g_fake_fail_after;

static void *next_handle(void)
{
    static int seq;
    seq++;
    return (void *)(uintptr_t)(0xFA000000u + (uint32_t)seq);
}

static int should_fail(void)
{
    /* 语义：第 N 次创建调用失败一次（g_fake_fail_after = N） */
    if (g_fake_fail_after > 0) {
        g_fake_fail_after--;
        if (g_fake_fail_after == 0) {
            return 1;
        }
    }
    return 0;
}

void fake_objs_reset(void)
{
    int i;
    g_fake_obj_count = 0;
    g_fake_fail_after = 0;
    for (i = 0; i < 64; i++) {
        g_fake_obj_log[i].kind = 0;
        g_fake_obj_log[i].name = NULL;
        g_fake_obj_log[i].stack_size = 0;
        g_fake_obj_log[i].msg_count = 0;
        g_fake_obj_log[i].msg_size = 0;
        g_fake_obj_log[i].priority = 0;
        g_fake_obj_log[i].has_static_mem = 0;
    }
}

static void record(fake_obj_kind_t kind, const char *name,
                   uint32_t stack_size, uint32_t msg_count, uint32_t msg_size,
                   int priority, int has_static_mem)
{
    if (g_fake_obj_count < 64) {
        fake_obj_record_t *r = &g_fake_obj_log[g_fake_obj_count++];
        r->kind = kind;
        r->name = name;
        r->stack_size = stack_size;
        r->msg_count = msg_count;
        r->msg_size = msg_size;
        r->priority = priority;
        r->has_static_mem = has_static_mem;
    }
}

osThreadId_t osThreadNew(osThreadFunc_t func, void *argument,
                         const osThreadAttr_t *attr)
{
    (void)func;
    (void)argument;
    if (should_fail()) {
        return NULL;
    }
    record(FAKE_OBJ_THREAD,
           attr ? attr->name : NULL,
           attr ? attr->stack_size : 0u,
           0u, 0u,
           attr ? (int)attr->priority : -1,
           attr && attr->stack_mem ? 1 : 0);
    return next_handle();
}

osMessageQueueId_t osMessageQueueNew(uint32_t msg_count, uint32_t msg_size,
                                     const osMessageQueueAttr_t *attr)
{
    if (should_fail()) {
        return NULL;
    }
    record(FAKE_OBJ_QUEUE, attr ? attr->name : NULL, 0u,
           msg_count, msg_size, -1, attr && attr->mq_mem ? 1 : 0);
    return next_handle();
}

osMutexId_t osMutexNew(const osMutexAttr_t *attr)
{
    if (should_fail()) {
        return NULL;
    }
    record(FAKE_OBJ_MUTEX, attr ? attr->name : NULL, 0u, 0u, 0u, -1, 0);
    return next_handle();
}

uint32_t osMessageQueueGet(osMessageQueueId_t mq_id, void *msg_ptr,
                           uint8_t *msg_prio, uint32_t timeout)
{
    (void)mq_id;
    (void)msg_ptr;
    (void)msg_prio;
    (void)timeout;
    return 0u; /* 主机测试不运行线程体 */
}

uint32_t osDelayUntil(uint32_t ticks)
{
    return ticks;
}

uint32_t osKernelGetTickFreq(void)
{
    return 1000u;
}

uint32_t osKernelGetTickCount(void)
{
    return 0u;
}
