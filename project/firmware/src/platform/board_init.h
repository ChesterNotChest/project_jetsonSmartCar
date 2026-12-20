/*
 * board_init.h - route_car 统一板级初始化（01）
 *
 * 职责：时钟使能、GPIO 默认安全状态（四轮停车、PC1/PC8 安全电平）、
 * 模块初始化顺序表与 PC1 状态 LED 节奏。
 * 02 合入电机驱动后，Motor_Stop 语义由驱动层提供；本层的
 * route_car_motor_safe_stop() 保证“任何时刻电机驱动脚处于低电平停车”。
 */
#ifndef BOARD_INIT_H
#define BOARD_INIT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 状态 LED 模式（design 决策 1）：待机 1 Hz 慢闪 / 运行常亮 / 故障 5 Hz 快闪 */
typedef enum {
    RC_LED_OFF = 0,     /* 灭 */
    RC_LED_STANDBY = 1, /* 1 Hz 慢闪（待机/倒计时） */
    RC_LED_RUN = 2,     /* 常亮（任务运行） */
    RC_LED_FAULT = 3    /* 5 Hz 快闪（故障/启动失败） */
} route_car_led_state_t;

/* 模块初始化函数：返回 0 成功，非 0 失败（含失败位） */
typedef uint32_t (*route_car_init_fn)(void);

typedef struct {
    const char *name;
    route_car_init_fn fn;
} route_car_module_init_t;

/* 模块初始化顺序表（按依赖顺序；uart1_port -> resources），平台逐项调用 */
extern const route_car_module_init_t ROUTE_CAR_MODULE_INIT_TABLE[];
extern const uint32_t ROUTE_CAR_MODULE_INIT_COUNT;

/* 统一板级初始化：GPIO 安全态 + 顺序表执行 + 启动标识打印。
 * 任一步失败：保持四轮停车，LED 进入 RC_LED_FAULT。 */
void route_car_board_init(void);

/* 板级初始化是否全部成功（顺序表全部返回 0） */
uint32_t route_car_board_ok(void);

/* 四轮电机驱动脚全部输出低电平（模式 B 低有效 = 停车）。
 * 启动首次动作；02 合入 PWM 后仍是故障路径的最终兜底。 */
void route_car_motor_safe_stop(void);

/* PC1 状态 LED 控制（LED 低有效：写 clr 亮、写 scr 灭） */
void route_car_led_set_state(route_car_led_state_t state);
route_car_led_state_t route_car_led_get_state(void);
/* 由运动线程每 10 ms 调用，按状态输出闪烁节奏 */
void route_car_led_service(void);

#ifdef __cplusplus
}
#endif

#endif /* BOARD_INIT_H */
