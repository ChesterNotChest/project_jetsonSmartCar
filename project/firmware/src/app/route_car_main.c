/*
 * route_car_main.c - route_car 唯一应用入口（01）
 *
 * RouteCarEntry 由 APP_FEATURE_INIT 注册，在 OHOS_SystemInit 中、调度器
 * 启动（LOS_Start）之前执行；与课程 demo 的独立入口（MotorEntry、
 * EncoderEntry、LED_Task、ChassisTestTask、MAIN_Entry）不同，本产品全镜像
 * 只有这一个应用初始化入口。
 *
 * 启动序列（design 决策 1）：
 *   板级 GPIO 安全态 + 四轮停车 -> 模块顺序表（uart1_port -> resources）
 *   -> 成功进入 RC_LED_STANDBY，失败进入 RC_LED_FAULT 且四轮保持停车。
 */
#include <stdio.h>
#include "ohos_init.h"
#include "board_init.h"
#include "route_car_resources.h"

static void RouteCarEntry(void)
{
    route_car_board_init();

    if (route_car_board_ok() && route_car_resources_ok()) {
        route_car_led_set_state(RC_LED_STANDBY);
        printf("[route_car] RouteCarEntry: READY (standby, motor=STOP)\n");
    } else {
        /* 停车已由 board_init 固化；LED 快闪报告启动失败 */
        route_car_led_set_state(RC_LED_FAULT);
        printf("[route_car] RouteCarEntry: INIT FAILED, tasks disabled\n");
    }
}

APP_FEATURE_INIT(RouteCarEntry);
