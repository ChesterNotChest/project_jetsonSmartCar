/*
 * route_car_resources.c - 启动阶段一次性创建固定资源（线程/队列/锁）并登记
 *
 * 01 骨架：线程体为最小存活循环；02（运动闭环）、03（串口协议）、05（采样）
 * 在各自 change 中替换/扩展线程职责。运行期禁止创建/删除内核对象与堆分配。
 */
#include <stdio.h>
#include <string.h>
#include "route_car_resources.h"
#include "board_init.h"
#include "uart1_port.h"

#if defined(ROUTE_CAR_TEST_HOOKS)
/* 仅测试构建：注入创建失败序列，验证失败位与停车行为 */
uint32_t g_test_fail_inject_step = 0u; /* 从 1 计数的第 N 次创建强制失败 */
uint32_t g_test_create_calls = 0u;     /* 已执行的创建调用计数 */
#endif

/* ==================== 静态存储（编译期数组，不占堆） ==================== */

/* 线程栈：8 字节对齐，避免与内核栈顶对齐假设冲突 */
static uint64_t s_motion_stack[RC_STACK_MOTION / sizeof(uint64_t)];
static uint64_t s_serial_rx_stack[RC_STACK_SERIAL_RX_CMD / sizeof(uint64_t)];
static uint64_t s_serial_tx_stack[RC_STACK_SERIAL_TX / sizeof(uint64_t)];
static uint64_t s_sampling_stack[RC_STACK_SAMPLING / sizeof(uint64_t)];

/* 队列消息存储 */
static uint8_t s_tx_control_mem[RC_Q_TX_CONTROL_COUNT * RC_Q_TX_CONTROL_MSG];
static uint8_t s_tx_telemetry_mem[RC_Q_TX_TELEMETRY_COUNT * RC_Q_TX_TELEMETRY_MSG];
static uint8_t s_serial_cmd_mem[RC_Q_SERIAL_CMD_COUNT * RC_Q_SERIAL_CMD_MSG];
static uint8_t s_sample_job_mem[RC_Q_SAMPLE_JOB_COUNT * RC_Q_SAMPLE_JOB_MSG];
static uint8_t s_sample_result_mem[RC_Q_SAMPLE_RESULT_COUNT * RC_Q_SAMPLE_RESULT_MSG];

static route_car_resources_t s_resources;

/* ==================== 创建辅助 ==================== */

static osThreadId_t create_thread(const char *name, osThreadFunc_t func,
                                  void *stack_mem, uint32_t stack_size,
                                  osPriority_t priority, uint32_t *fail_bits,
                                  uint32_t bit)
{
    osThreadAttr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.name = name;
    attr.attr_bits = 0u;
    attr.cb_mem = NULL;   /* 控制块启动期从堆分配（见头文件说明） */
    attr.cb_size = 0u;
    attr.stack_mem = stack_mem;
    attr.stack_size = stack_size;
    attr.priority = priority;

#if defined(ROUTE_CAR_TEST_HOOKS)
    g_test_create_calls++;
    if (g_test_fail_inject_step == g_test_create_calls) {
        *fail_bits |= bit;
        return NULL;
    }
#endif

    osThreadId_t id = osThreadNew(func, NULL, &attr);
    if (id == NULL) {
        *fail_bits |= bit;
    }
    return id;
}

static osMessageQueueId_t create_queue(const char *name, uint32_t count,
                                       uint32_t msg_size, uint8_t *mem,
                                       uint32_t *fail_bits, uint32_t bit)
{
    osMessageQueueAttr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.name = name;
    attr.attr_bits = 0u;
    attr.cb_mem = NULL;
    attr.cb_size = 0u;
    attr.mq_mem = mem;
    attr.mq_size = count * msg_size;

#if defined(ROUTE_CAR_TEST_HOOKS)
    g_test_create_calls++;
    if (g_test_fail_inject_step == g_test_create_calls) {
        *fail_bits |= bit;
        return NULL;
    }
#endif

    osMessageQueueId_t id = osMessageQueueNew(count, msg_size, &attr);
    if (id == NULL) {
        *fail_bits |= bit;
    }
    return id;
}

static osMutexId_t create_mutex(const char *name, uint32_t *fail_bits,
                                uint32_t bit)
{
    osMutexAttr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.name = name;
    attr.attr_bits = osMutexPrioInherit; /* ADC 等共享资源使用优先级继承 */
    attr.cb_mem = NULL;
    attr.cb_size = 0u;

#if defined(ROUTE_CAR_TEST_HOOKS)
    g_test_create_calls++;
    if (g_test_fail_inject_step == g_test_create_calls) {
        *fail_bits |= bit;
        return NULL;
    }
#endif

    osMutexId_t id = osMutexNew(&attr);
    if (id == NULL) {
        *fail_bits |= bit;
    }
    return id;
}

/* ==================== 堆快照 ==================== */

extern unsigned int __heap_start; /* 链接脚本符号（target_config.h 同名声明） */
extern unsigned int __heap_end;

static void take_heap_snapshot(void)
{
    extern uint32_t LOS_MemTotalUsedGet(void *pool);
    uint32_t total = (uint32_t)((uintptr_t)&__heap_end - (uintptr_t)&__heap_start);
    uint32_t used = LOS_MemTotalUsedGet((void *)&__heap_start);
    s_resources.heap_total = total;
    s_resources.heap_used = used;
    s_resources.heap_free = (total >= used) ? (total - used) : 0u;
}

/* ==================== 线程入口（01 骨架） ==================== */

/*
 * motion：10 ms 周期。01 职责 = 状态 LED 节奏驱动（design 决策 1）；
 * 02 在该周期内接管编码器读清、速度闭环与电机输出。
 */
void route_car_motion_thread(void *argument)
{
    (void)argument;
    const uint32_t period_ticks = osKernelGetTickFreq() / 100u; /* 10 ms */
    uint32_t wake = osKernelGetTickCount() + period_ticks;
    for (;;) {
        route_car_led_service();
        wake += period_ticks;
        osDelayUntil(wake);
    }
}

/*
 * serial_rx_cmd：03 接管后解析 RX 行帧并投递 serial_cmd_q；
 * 01 骨架仅保持存活，等待命令消息。
 */
void route_car_serial_rx_thread(void *argument)
{
    (void)argument;
    uint8_t msg[RC_Q_SERIAL_CMD_MSG];
    for (;;) {
        (void)osMessageQueueGet(s_resources.serial_cmd_q, msg, NULL,
                                osWaitForever);
        /* 03: 解析帧 -> 提交运动命令/状态响应 */
    }
}

/*
 * serial_tx：1 ms 轮询推进 USART1 TX 单槽（uart1_port 字节级发送）；
 * 03 接管后按 tx_control_q 逐帧写入并处理 ACK 完成通知。
 */
void route_car_serial_tx_thread(void *argument)
{
    (void)argument;
    const uint32_t period_ticks = osKernelGetTickFreq() / 1000u; /* 1 ms */
    uint32_t wake = osKernelGetTickCount() + period_ticks;
    for (;;) {
        uart1_tx_service();
        wake += period_ticks;
        osDelayUntil(wake);
    }
}

/*
 * sampling：05 接管后执行 ADC2 采样；01 骨架等待采样任务消息。
 */
void route_car_sampling_thread(void *argument)
{
    (void)argument;
    uint8_t job[RC_Q_SAMPLE_JOB_MSG];
    for (;;) {
        (void)osMessageQueueGet(s_resources.sample_job_q, job, NULL,
                                osWaitForever);
        /* 05: 共享 ADC2 采样 -> sample_result_q 回传 */
    }
}

/* ==================== 启动创建 ==================== */

uint32_t route_car_resources_init(void)
{
    memset(&s_resources, 0, sizeof(s_resources));

    /* 创建顺序固定：互斥锁 -> 队列 -> 线程（design 决策 3 顺序） */
    s_resources.state_mutex = create_mutex("rc_state_mutex",
                                           &s_resources.fail_bits,
                                           RC_RES_FAIL_STATE_MUTEX);
    s_resources.result_mutex = create_mutex("rc_result_mutex",
                                            &s_resources.fail_bits,
                                            RC_RES_FAIL_RESULT_MUTEX);
    s_resources.calibration_mutex = create_mutex("rc_calib_mutex",
                                                 &s_resources.fail_bits,
                                                 RC_RES_FAIL_CALIB_MUTEX);
    s_resources.adc_mutex = create_mutex("rc_adc_mutex",
                                         &s_resources.fail_bits,
                                         RC_RES_FAIL_ADC_MUTEX);

    s_resources.tx_control_q = create_queue("rc_tx_control_q",
                                            RC_Q_TX_CONTROL_COUNT,
                                            RC_Q_TX_CONTROL_MSG,
                                            s_tx_control_mem,
                                            &s_resources.fail_bits,
                                            RC_RES_FAIL_TX_CONTROL_Q);
    s_resources.tx_telemetry_q = create_queue("rc_tx_telemetry_q",
                                              RC_Q_TX_TELEMETRY_COUNT,
                                              RC_Q_TX_TELEMETRY_MSG,
                                              s_tx_telemetry_mem,
                                              &s_resources.fail_bits,
                                              RC_RES_FAIL_TX_TELEMETRY_Q);
    s_resources.serial_cmd_q = create_queue("rc_serial_cmd_q",
                                            RC_Q_SERIAL_CMD_COUNT,
                                            RC_Q_SERIAL_CMD_MSG,
                                            s_serial_cmd_mem,
                                            &s_resources.fail_bits,
                                            RC_RES_FAIL_SERIAL_CMD_Q);
    s_resources.sample_job_q = create_queue("rc_sample_job_q",
                                            RC_Q_SAMPLE_JOB_COUNT,
                                            RC_Q_SAMPLE_JOB_MSG,
                                            s_sample_job_mem,
                                            &s_resources.fail_bits,
                                            RC_RES_FAIL_SAMPLE_JOB_Q);
    s_resources.sample_result_q = create_queue("rc_sample_result_q",
                                               RC_Q_SAMPLE_RESULT_COUNT,
                                               RC_Q_SAMPLE_RESULT_MSG,
                                               s_sample_result_mem,
                                               &s_resources.fail_bits,
                                               RC_RES_FAIL_SAMPLE_RESULT_Q);

    s_resources.motion = create_thread("rc_motion",
                                       route_car_motion_thread,
                                       s_motion_stack, RC_STACK_MOTION,
                                       osPriorityAboveNormal,
                                       &s_resources.fail_bits,
                                       RC_RES_FAIL_MOTION_THREAD);
    s_resources.serial_rx_cmd = create_thread("rc_serial_rx_cmd",
                                              route_car_serial_rx_thread,
                                              s_serial_rx_stack,
                                              RC_STACK_SERIAL_RX_CMD,
                                              osPriorityNormal,
                                              &s_resources.fail_bits,
                                              RC_RES_FAIL_RX_CMD_THREAD);
    s_resources.serial_tx = create_thread("rc_serial_tx",
                                          route_car_serial_tx_thread,
                                          s_serial_tx_stack,
                                          RC_STACK_SERIAL_TX,
                                          osPriorityNormal,
                                          &s_resources.fail_bits,
                                          RC_RES_FAIL_TX_THREAD);
    s_resources.sampling = create_thread("rc_sampling",
                                         route_car_sampling_thread,
                                         s_sampling_stack, RC_STACK_SAMPLING,
                                         osPriorityNormal,
                                         &s_resources.fail_bits,
                                         RC_RES_FAIL_SAMPLING_THREAD);

    take_heap_snapshot();
    return s_resources.fail_bits;
}

uint32_t route_car_resources_ok(void)
{
    return (s_resources.fail_bits == 0u) ? 1u : 0u;
}

const route_car_resources_t *route_car_resources_get(void)
{
    return &s_resources;
}

void route_car_resources_summary(char *buf, uint32_t buf_size)
{
    if (buf == NULL || buf_size == 0u) {
        return;
    }
    (void)snprintf(buf, buf_size,
                   "threads=%u/%u queues=%u/%u mutexes=%u/%u fail=0x%08x "
                   "heap_total=%u heap_used=%u heap_free=%u",
                   (s_resources.motion && s_resources.serial_rx_cmd &&
                    s_resources.serial_tx && s_resources.sampling) ? 4u : 0u,
                   4u,
                   (s_resources.tx_control_q && s_resources.tx_telemetry_q &&
                    s_resources.serial_cmd_q && s_resources.sample_job_q &&
                    s_resources.sample_result_q) ? 5u : 0u,
                   5u,
                   (s_resources.state_mutex && s_resources.result_mutex &&
                    s_resources.calibration_mutex && s_resources.adc_mutex)
                       ? 4u
                       : 0u,
                   4u,
                   (unsigned int)s_resources.fail_bits,
                   (unsigned int)s_resources.heap_total,
                   (unsigned int)s_resources.heap_used,
                   (unsigned int)s_resources.heap_free);
}
