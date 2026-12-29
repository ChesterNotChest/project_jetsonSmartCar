/*
 * test_board_init.c - 板级初始化顺序/停车标志/LED 故障状态主机测试
 * （tasks.md 1.2/4.2）
 *
 * 编译：gcc -DROUTE_CAR_HOST_TEST ../../firmware/src/platform/board_init.c
 *            test_board_init.c host_stubs/cmsis_os2_fake.c host_stubs/at32_fake.c
 * 断言：
 *  B1 模块顺序表依次调用 uart1_port -> resources，成功时 board_ok
 *  B2 首次动作四轮停车：8 个电机脚全部输出低电平
 *  B3 PC1 状态 LED 初始高电平（灭）、PC8 高电平
 *  B4 资源初始化失败 -> board_ok()==0、LED=FAULT、电机脚保持低电平
 *  B5 LED 节奏：STANDBY 每 50 次翻转、FAULT 每 10 次翻转、RUN 常亮
 */
#include <stdio.h>
#include <string.h>
#include "board_init.h"
#include "cmsis_os2_fake.h"
#include "at32_fake.h"

/* 模块桩：记录调用顺序，返回值可注入 */
static char g_module_order[8][32];
static int g_module_calls;
static uint32_t g_uart_ret;
static uint32_t g_resources_ret;

uint32_t uart1_port_init(void)
{
    strncpy(g_module_order[g_module_calls++], "uart1_port", 31);
    return g_uart_ret;
}

uint32_t route_car_resources_init(void)
{
    strncpy(g_module_order[g_module_calls++], "resources", 31);
    return g_resources_ret;
}

void route_car_resources_summary(char *buf, uint32_t buf_size)
{
    snprintf(buf, buf_size, "summary-stub");
}

/* board_init.c 引用的其余符号在主机测试下由 -include at32_fake.h 提供 */

static int failures;

#define CHECK(cond, msg)                                                    \
    do {                                                                    \
        if (cond) {                                                         \
            printf("  PASS: %s\n", msg);                                    \
        } else {                                                            \
            printf("  FAIL: %s\n", msg);                                    \
            failures++;                                                     \
        }                                                                   \
    } while (0)

static uint32_t odt_pin(int port, uint16_t pin)
{
    return g_fake_gpio[port].odt & pin;
}

int main(void)
{
    uint32_t i;

    printf("B1/B2/B3: success path\n");
    at32_fake_reset();
    g_module_calls = 0;
    g_uart_ret = 0;
    g_resources_ret = 0;
    route_car_board_init();
    CHECK(g_module_calls == 2 &&
          strcmp(g_module_order[0], "uart1_port") == 0 &&
          strcmp(g_module_order[1], "resources") == 0,
          "module order: uart1_port -> resources");
    CHECK(route_car_board_ok() == 1u, "board_ok on success");

    /* 四轮停车：M1 PA0/PA1、M2 PB10/PB11、M3 PD14/PD15、M4 PE5/PE6 全部低 */
    {
        int stop_ok = 1;
        int ports[4] = {0, 1, 3, 4}; /* A, B, D, E */
        uint16_t pins[4][2] = {{GPIO_PINS_0, GPIO_PINS_1},
                               {GPIO_PINS_10, GPIO_PINS_11},
                               {GPIO_PINS_14, GPIO_PINS_15},
                               {GPIO_PINS_5, GPIO_PINS_6}};
        for (i = 0; i < 4; i++) {
            if (odt_pin(ports[i], pins[i][0]) || odt_pin(ports[i], pins[i][1])) {
                stop_ok = 0;
            }
        }
        CHECK(stop_ok, "all 8 motor pins output low (four wheels stopped)");
    }
    /* 电机脚必须配置为输出模式（四个组各一条 gpio_init 记录） */
    {
        int ports[4] = {0, 1, 3, 4};
        uint16_t pins[4] = {GPIO_PINS_0 | GPIO_PINS_1,
                            GPIO_PINS_10 | GPIO_PINS_11,
                            GPIO_PINS_14 | GPIO_PINS_15,
                            GPIO_PINS_5 | GPIO_PINS_6};
        int cfg_ok = 0;
        for (i = 0; (int)i < g_fake_gpio_init_count; i++) {
            uint32_t w;
            for (w = 0; w < 4; w++) {
                if (g_fake_gpio_init_log[i].mode == GPIO_MODE_OUTPUT &&
                    g_fake_gpio_init_log[i].port == ports[w] &&
                    g_fake_gpio_init_log[i].pins == pins[w]) {
                    cfg_ok++;
                }
            }
        }
        CHECK(cfg_ok == 4, "all four motor pin groups configured as outputs");
    }
    CHECK(odt_pin(2, GPIO_PINS_1) != 0u, "PC1 LED high (off) at init");
    CHECK(odt_pin(2, GPIO_PINS_8) != 0u, "PC8 high (PM2.5 LED off) at init");
    CHECK(g_fake_crm_enables[CRM_GPIOA_PERIPH_CLOCK] > 0 &&
          g_fake_crm_enables[CRM_GPIOB_PERIPH_CLOCK] > 0 &&
          g_fake_crm_enables[CRM_GPIOC_PERIPH_CLOCK] > 0 &&
          g_fake_crm_enables[CRM_GPIOD_PERIPH_CLOCK] > 0 &&
          g_fake_crm_enables[CRM_GPIOE_PERIPH_CLOCK] > 0,
          "GPIOA..E peripheral clocks enabled");

    printf("B4: failure path\n");
    at32_fake_reset();
    g_module_calls = 0;
    g_uart_ret = 0;
    g_resources_ret = 5u; /* 注入资源创建失败 */
    route_car_board_init();
    CHECK(route_car_board_ok() == 0u, "board_ok false on module failure");
    CHECK(route_car_led_get_state() == RC_LED_FAULT, "LED state = FAULT");
    {
        int stop_ok = 1;
        int ports[4] = {0, 1, 3, 4};
        uint16_t pins[4][2] = {{GPIO_PINS_0, GPIO_PINS_1},
                               {GPIO_PINS_10, GPIO_PINS_11},
                               {GPIO_PINS_14, GPIO_PINS_15},
                               {GPIO_PINS_5, GPIO_PINS_6}};
        for (i = 0; i < 4; i++) {
            if (odt_pin(ports[i], pins[i][0]) || odt_pin(ports[i], pins[i][1])) {
                stop_ok = 0;
            }
        }
        CHECK(stop_ok, "motor pins remain low after failure (safe stop)");
    }

    printf("B5: LED patterns\n");
    at32_fake_reset();
    {
        uint32_t before, after;
        route_car_led_set_state(RC_LED_STANDBY);
        before = odt_pin(2, GPIO_PINS_1);
        for (i = 0; i < 49; i++) {
            route_car_led_service();
        }
        after = odt_pin(2, GPIO_PINS_1);
        CHECK(before == after, "standby: no toggle before 50 ticks");
        route_car_led_service();
        after = odt_pin(2, GPIO_PINS_1);
        CHECK(before != after, "standby: toggles at tick 50 (1 Hz)");
    }
    {
        uint32_t before, after;
        route_car_led_set_state(RC_LED_FAULT);
        before = odt_pin(2, GPIO_PINS_1);
        for (i = 0; i < 9; i++) {
            route_car_led_service();
        }
        after = odt_pin(2, GPIO_PINS_1);
        CHECK(before == after, "fault: no toggle before 10 ticks");
        route_car_led_service();
        after = odt_pin(2, GPIO_PINS_1);
        CHECK(before != after, "fault: toggles at tick 10 (5 Hz)");
    }
    {
        route_car_led_set_state(RC_LED_RUN);
        route_car_led_service();
        CHECK(odt_pin(2, GPIO_PINS_1) == 0u, "run: LED on (active low)");
        route_car_led_set_state(RC_LED_OFF);
        route_car_led_service();
        CHECK(odt_pin(2, GPIO_PINS_1) != 0u, "off: LED off");
    }

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "ALL PASS", failures);
    return failures ? 1 : 0;
}
