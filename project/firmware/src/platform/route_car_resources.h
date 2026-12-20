/*
 * route_car_resources.h - route_car 固定生命周期资源表（01 骨架，02-05 共享输入）
 *
 * 约束（openspec change 01, controller-foundation）：
 *  - 所有线程 / 消息队列 / 互斥锁在启动线程内一次性创建，运行期不创建、
 *    不删除、不分配堆；复位通过重新上电完成。
 *  - 栈与队列数据存储均为编译期静态数组；控制块由内核在启动期从堆分配，
 *    启动完成后堆空闲量保持稳定。
 *  - 资源条目按“名称 / 归属 change / 类型 / 容量 / 优先级”登记，
 *    evidence/build/resource_table.json 与下表保持一致。
 *  - 02/03/04/05 在各自 change 中更新所属条目（不得在运行路径新建对象）。
 */
#ifndef ROUTE_CAR_RESOURCES_H
#define ROUTE_CAR_RESOURCES_H

#include <stdint.h>
#include "cmsis_os2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 初值容量与优先级（design 决策 3） ==================== */

/* 线程栈（字节，静态存储） */
#define RC_STACK_MOTION        2048u /* 02/04 motion：10 ms 周期，高于 normal */
#define RC_STACK_SERIAL_RX_CMD 2048u /* 03   serial_rx_cmd：行帧解析 */
#define RC_STACK_SERIAL_TX     2048u /* 03   serial_tx：控制响应/遥测发送 */
#define RC_STACK_SAMPLING      2048u /* 05   sampling：ADC2 采样 */

/* 队列 */
#define RC_Q_TX_CONTROL_COUNT   8u    /* 03 控制响应与 ACK，8 x 256 B */
#define RC_Q_TX_CONTROL_MSG     256u
#define RC_Q_TX_TELEMETRY_COUNT 1u    /* 03 遥测单槽，1 x 256 B */
#define RC_Q_TX_TELEMETRY_MSG   256u
#define RC_Q_SERIAL_CMD_COUNT   16u   /* 03/04 串口->运动线程命令，16 x 32 B */
#define RC_Q_SERIAL_CMD_MSG     32u
#define RC_Q_SAMPLE_JOB_COUNT   4u    /* 04/05 采样任务交接，4 x 48 B */
#define RC_Q_SAMPLE_JOB_MSG     48u
#define RC_Q_SAMPLE_RESULT_COUNT 4u   /* 04/05 采样结果回传，4 x 48 B */
#define RC_Q_SAMPLE_RESULT_MSG  48u

/* USART1 接收环形缓冲（01/03 归属，定义在 uart1_port） */
#define RC_RX_RING_SIZE         1024u

/* 互斥锁（静态计数，控制块启动期分配） */
#define RC_MUTEX_COUNT          4u    /* state / result / calibration / adc */

/* 资源创建失败位（route_car_resources_init 汇总） */
#define RC_RES_FAIL_MOTION_THREAD   (1u << 0)
#define RC_RES_FAIL_RX_CMD_THREAD   (1u << 1)
#define RC_RES_FAIL_TX_THREAD       (1u << 2)
#define RC_RES_FAIL_SAMPLING_THREAD (1u << 3)
#define RC_RES_FAIL_TX_CONTROL_Q    (1u << 4)
#define RC_RES_FAIL_TX_TELEMETRY_Q  (1u << 5)
#define RC_RES_FAIL_SERIAL_CMD_Q    (1u << 6)
#define RC_RES_FAIL_SAMPLE_JOB_Q    (1u << 7)
#define RC_RES_FAIL_SAMPLE_RESULT_Q (1u << 8)
#define RC_RES_FAIL_STATE_MUTEX     (1u << 9)
#define RC_RES_FAIL_RESULT_MUTEX    (1u << 10)
#define RC_RES_FAIL_CALIB_MUTEX     (1u << 11)
#define RC_RES_FAIL_ADC_MUTEX       (1u << 12)

/* ==================== 资源冲突表（design 决策 5，静态登记） ==================== */

typedef struct {
    const char *name;       /* 资源名，如 "TMR2_CH1_CH2" */
    const char *pins;       /* 引脚/实例，如 "PA0/PA1"；无引脚填 "-" */
    const char *owner;      /* 唯一归属 change，如 "02" */
    const char *note;       /* 配置要点 */
} route_car_conflict_entry_t;

/* 外设/引脚/中断唯一归属表；verify_foundation.py 核对覆盖与无重复初始化 */
static const route_car_conflict_entry_t ROUTE_CAR_CONFLICT_TABLE[] = {
    /* 电机 PWM（02） */
    { "TMR2_CH1_CH2_M1", "PA0/PA1",       "02", "PWM mode B, active low; TMR2_MUX_10 同时服务 M2" },
    { "TMR2_CH3_CH4_M2", "PB10/PB11",     "02", "TMR2_MUX_10; CCTRL 校验 0x1111" },
    { "TMR4_CH3_CH4_M3", "PD14/PD15",     "02", "TMR4_MUX; CCTRL 校验 0x1100; 不启用板载 LED3/LED4" },
    { "TMR9_CH1_CH2_M4", "PE5/PE6",       "02", "TMR9_MUX; CCTRL 校验 0x0011" },
    /* 编码器 EXINT（02） */
    { "EXINT2_ENC_M1",   "PA2/PA3",       "02", "Flash 向量强符号; NVIC 优先级 1; 不调用 LOS_HwiCreate" },
    { "EXINT0_ENC_M2",   "PB0/PB1",       "02", "同上" },
    { "EXINT15_10_ENC_M3", "PB13/PB12",   "02", "同上" },
    { "EXINT9_5_ENC_M4", "PB9/PB8",       "02", "同上" },
    /* 串口（01/03） */
    { "USART1",          "PA9_TX/PA10_RX","01/03", "115200 8N1 无流控; RX 中断优先级 2; USART1_MUX 关闭" },
    /* ADC / PM2.5 脉冲（05） */
    { "ADC2_IN4_MQ2",    "PA4",           "05", "共享 ADC2 互斥, 12 位右对齐" },
    { "ADC2_IN6_PM25",   "PA6",           "05", "共享 ADC2 互斥" },
    { "GPIO_PC8_PM25_LED","PC8",          "05", "推挽输出, 上电高电平, 低有效脉冲" },
    { "TMR3_PULSE",      "-",             "05", "内部 1 MHz 计数, 280/23/9680 us 时序; NVIC 优先级低于编码器" },
    /* 状态 LED（01） */
    { "GPIO_PC1_LED",    "PC1",           "01", "推挽输出, 待机/运行/故障指示" },
    /* 系统节拍（内核） */
    { "SysTick",         "-",             "kernel", "1000 Hz; 单调时间换算与回绕保护由各模块共享" },
    /* 保留未用 */
    { "TMR1_5_6_7_8_10_11", "-",          "unused", "不初始化、不分配; 扩展时更新资源表" },
    { "DMA1",            "-",             "unused", "首版不启用 DMA" },
    { "USART2",          "-",             "unused", "不初始化（原课程打印串口）" },
    { "I2C3_BME",        "PA8/PC9",       "unused", "默认不加载" },
    { "SPI2",            "-",             "unused", "与 M3 编码器复用脚, 不启用" },
    { "GPIO_PC2_BUZZER", "PC2",           "unused", "器件类型/极性未确认" },
};

#define ROUTE_CAR_CONFLICT_TABLE_LEN \
    (sizeof(ROUTE_CAR_CONFLICT_TABLE) / sizeof(ROUTE_CAR_CONFLICT_TABLE[0]))

/* ==================== 运行期句柄与状态 ==================== */

typedef struct {
    osThreadId_t        motion;
    osThreadId_t        serial_rx_cmd;
    osThreadId_t        serial_tx;
    osThreadId_t        sampling;
    osMessageQueueId_t  tx_control_q;
    osMessageQueueId_t  tx_telemetry_q;
    osMessageQueueId_t  serial_cmd_q;
    osMessageQueueId_t  sample_job_q;
    osMessageQueueId_t  sample_result_q;
    osMutexId_t         state_mutex;
    osMutexId_t         result_mutex;
    osMutexId_t         calibration_mutex;
    osMutexId_t         adc_mutex;
    uint32_t            fail_bits;      /* RC_RES_FAIL_* 汇总 */
    /* 堆快照（资源创建完成后记录，运行期应保持稳定） */
    uint32_t            heap_total;
    uint32_t            heap_used;
    uint32_t            heap_free;
} route_car_resources_t;

/* ==================== 接口 ==================== */

/* 启动阶段一次性创建全部固定资源；返回 fail_bits（0 = 全部成功） */
uint32_t route_car_resources_init(void);

/* 资源是否全部创建成功（任务接口可执行的前提，03/04 沿用） */
uint32_t route_car_resources_ok(void);

/* 运行期句柄快照（只读） */
const route_car_resources_t *route_car_resources_get(void);

/* 资源创建结果摘要（供启动日志打印，长度固定） */
void route_car_resources_summary(char *buf, uint32_t buf_size);

/* 线程入口（01 骨架；02/03/05 扩展各自职责） */
void route_car_motion_thread(void *argument);
void route_car_serial_rx_thread(void *argument);
void route_car_serial_tx_thread(void *argument);
void route_car_sampling_thread(void *argument);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_RESOURCES_H */
