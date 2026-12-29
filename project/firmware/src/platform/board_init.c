/*
 * board_init.c - route_car 统一板级初始化（01）
 *
 * 启动顺序（design 决策 1）：
 *   板级时钟 + 电机 GPIO 低电平停车 -> PC1/PC8 安全电平
 *   -> 模块初始化顺序表（uart1_port -> resources）
 *   -> 打印启动标识与资源摘要
 * 启动失败：四轮保持停车，状态 LED 快闪（RC_LED_FAULT）。
 */
#include <stdio.h>
#include "board_init.h"
#include "route_car_resources.h"
#include "uart1_port.h"

#ifndef ROUTE_CAR_HOST_TEST
#include "at32f403a_407.h"
#include "at32f403a_407_gpio.h"
#endif

/* ==================== 引脚资源（与 route_car_resources.h 冲突表一致） ==================== */

/* M1 PA0/PA1，M2 PB10/PB11，M3 PD14/PD15，M4 PE5/PE6（电机 IN_A/IN_B） */
#define M1_GPIO          GPIOA
#define M1_PINS          (GPIO_PINS_0 | GPIO_PINS_1)
#define M2_GPIO          GPIOB
#define M2_PINS          (GPIO_PINS_10 | GPIO_PINS_11)
#define M3_GPIO          GPIOD
#define M3_PINS          (GPIO_PINS_14 | GPIO_PINS_15)
#define M4_GPIO          GPIOE
#define M4_PINS          (GPIO_PINS_5 | GPIO_PINS_6)

/* PC1 状态 LED（低有效）；PC8 PM2.5 LED 驱动（上电高电平 = 熄灭） */
#define STATUS_LED_GPIO  GPIOC
#define STATUS_LED_PIN   GPIO_PINS_1
#define PM25_LED_GPIO    GPIOC
#define PM25_LED_PIN     GPIO_PINS_8

/* ==================== 模块初始化顺序表 ==================== */

/* uart1_port_init / route_car_resources_init 原型由各自头文件提供 */
extern uint32_t uart1_port_init(void);
extern uint32_t route_car_resources_init(void);

const route_car_module_init_t ROUTE_CAR_MODULE_INIT_TABLE[] = {
    { "uart1_port", uart1_port_init },      /* USART1 RX 中断 + 环形缓冲 */
    { "resources", route_car_resources_init }, /* 固定线程/队列/锁 + 堆快照 */
};
const uint32_t ROUTE_CAR_MODULE_INIT_COUNT =
    sizeof(ROUTE_CAR_MODULE_INIT_TABLE) / sizeof(ROUTE_CAR_MODULE_INIT_TABLE[0]);

static uint32_t s_board_fail_bits;

/* ==================== GPIO 默认安全状态 ==================== */

static void gpio_pins_to_output_low(void *gpio, uint16_t pins)
{
    gpio_init_type cfg;
    gpio_default_para_init(&cfg);
    cfg.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    cfg.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    cfg.gpio_mode = GPIO_MODE_OUTPUT;
    cfg.gpio_pins = pins;
    cfg.gpio_pull = GPIO_PULL_NONE;
    gpio_init((gpio_type *)gpio, &cfg);
    gpio_bits_reset((gpio_type *)gpio, pins);
}

void route_car_motor_safe_stop(void)
{
    /* 四轮电机 IN_A/IN_B 全部输出低电平：PWM mode B 低有效下即停车 */
    gpio_pins_to_output_low(M1_GPIO, M1_PINS);
    gpio_pins_to_output_low(M2_GPIO, M2_PINS);
    gpio_pins_to_output_low(M3_GPIO, M3_PINS);
    gpio_pins_to_output_low(M4_GPIO, M4_PINS);
}

static void route_car_gpio_safe_state(void)
{
    /* 外设时钟：电机/编码器/串口/ADC/LED 所用 GPIO 全部使能，
     * 与资源冲突表一致；TMR/USART/ADC 外设时钟由所属 change 使能 */
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOD_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, TRUE);

    /* 首次动作：四轮停车（电机驱动脚低电平） */
    route_car_motor_safe_stop();

    /* PC8：PM2.5 LED 驱动脚上电高电平（熄灭），05 接管脉冲时序 */
    {
        gpio_init_type cfg;
        gpio_default_para_init(&cfg);
        cfg.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
        cfg.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
        cfg.gpio_mode = GPIO_MODE_OUTPUT;
        cfg.gpio_pins = PM25_LED_PIN;
        cfg.gpio_pull = GPIO_PULL_NONE;
        gpio_init(PM25_LED_GPIO, &cfg);
        gpio_bits_set(PM25_LED_GPIO, PM25_LED_PIN);
    }

    /* PC1 状态 LED：输出高电平（低有效 = 熄灭） */
    {
        gpio_init_type cfg;
        gpio_default_para_init(&cfg);
        cfg.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
        cfg.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
        cfg.gpio_mode = GPIO_MODE_OUTPUT;
        cfg.gpio_pins = STATUS_LED_PIN;
        cfg.gpio_pull = GPIO_PULL_NONE;
        gpio_init(STATUS_LED_GPIO, &cfg);
        gpio_bits_set(STATUS_LED_GPIO, STATUS_LED_PIN);
    }
}

/* ==================== PC1 状态 LED 节奏 ==================== */

static route_car_led_state_t s_led_state = RC_LED_OFF;
static uint32_t s_led_service_tick;

static void led_write(uint32_t on)
{
    /* 低有效：点亮写 clr、熄灭写 scr（与 SDK 语义一致，主机桩可观测） */
    if (on) {
        gpio_bits_reset(STATUS_LED_GPIO, STATUS_LED_PIN);
    } else {
        gpio_bits_set(STATUS_LED_GPIO, STATUS_LED_PIN);
    }
}

void route_car_led_set_state(route_car_led_state_t state)
{
    s_led_state = state;
    s_led_service_tick = 0u;
}

route_car_led_state_t route_car_led_get_state(void)
{
    return s_led_state;
}

void route_car_led_service(void)
{
    s_led_service_tick++;
    switch (s_led_state) {
    case RC_LED_STANDBY: /* 1 Hz：每 500 ms 翻转（10 ms 周期 x 50） */
        if (s_led_service_tick >= 50u) {
            s_led_service_tick = 0u;
            led_write(STATUS_LED_GPIO->odt & STATUS_LED_PIN ? 1u : 0u);
        }
        break;
    case RC_LED_RUN:     /* 常亮 */
        led_write(1u);
        break;
    case RC_LED_FAULT:   /* 5 Hz：每 100 ms 翻转（10 ms 周期 x 10） */
        if (s_led_service_tick >= 10u) {
            s_led_service_tick = 0u;
            led_write(STATUS_LED_GPIO->odt & STATUS_LED_PIN ? 1u : 0u);
        }
        break;
    case RC_LED_OFF:
    default:
        led_write(0u);
        break;
    }
}

/* ==================== 统一初始化 ==================== */

uint32_t route_car_board_ok(void)
{
    return (s_board_fail_bits == 0u) ? 1u : 0u;
}

void route_car_board_init(void)
{
    uint32_t i;
    char summary[160];

    s_board_fail_bits = 0u;

    /* 1. GPIO 默认安全状态 + 首次动作四轮停车 */
    route_car_gpio_safe_state();
    printf("[route_car] board: gpio safe, motor=STOP, led=OFF, pc8=HIGH\n");

    /* 2. 模块初始化顺序表（uart1_port -> resources），失败置位并继续登记 */
    for (i = 0; i < ROUTE_CAR_MODULE_INIT_COUNT; i++) {
        uint32_t ret = ROUTE_CAR_MODULE_INIT_TABLE[i].fn();
        if (ret != 0u) {
            s_board_fail_bits |= (1u << i);
            printf("[route_car] module init FAILED: %s ret=0x%08x\n",
                   ROUTE_CAR_MODULE_INIT_TABLE[i].name, (unsigned int)ret);
        }
    }

    /* 3. 启动标识与资源摘要 */
    route_car_resources_summary(summary, sizeof(summary));
    printf("[route_car] %s\n", summary);

    if (s_board_fail_bits != 0u) {
        /* 失败：保持四轮停车（GPIO 低电平已固化），LED 快闪 */
        route_car_motor_safe_stop();
        route_car_led_set_state(RC_LED_FAULT);
    }
}
