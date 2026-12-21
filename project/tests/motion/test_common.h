#ifndef ROUTE_CAR_MOTION_TEST_COMMON_H
#define ROUTE_CAR_MOTION_TEST_COMMON_H

#include <stdio.h>
#include <string.h>

#include "calibration.h"
#include "cmsis_os2.h"
#include "motion_control.h"
#include "motion_stubs.h"
#include "wheel_map.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                         \
        }                                                                     \
    } while (0)

static inline int test_cmd(const char *action, const char *const *args,
                           uint32_t arg_count, const char *expected_payload,
                           const char *expected_error)
{
    calibration_result_t result;
    int rc = calibration_command(action, args, arg_count, &result);

    if (expected_error != NULL) {
        if (rc == 0 || result.ok ||
            strcmp(result.error_code, expected_error) != 0) {
            fprintf(stderr,
                    "FAIL cmd %s expected ERR %s got ok=%d code=%s payload=%s\n",
                    action, expected_error, (int)result.ok,
                    result.error_code, result.payload);
            return -1;
        }
        return 0;
    }
    if (rc != 0 || !result.ok) {
        fprintf(stderr, "FAIL cmd %s rc=%d err=%s\n", action, rc,
                result.error_code);
        return -1;
    }
    if (expected_payload != NULL &&
        strcmp(result.payload, expected_payload) != 0) {
        fprintf(stderr, "FAIL cmd %s payload got '%s' want '%s'\n", action,
                result.payload, expected_payload);
        return -1;
    }
    return 0;
}

static inline int test_cmd_ok(const char *action, const char *const *args,
                              uint32_t arg_count)
{
    return test_cmd(action, args, arg_count, NULL, NULL);
}

static inline int test_load_calibration(uint32_t version)
{
    char version_str[16];
    const char *v_args[1];
    const char *map_args[4] = {"1", "2", "3", "4"};
    const char *sign_args[8] = {"1", "1", "1", "1", "1", "1", "1", "1"};
    const char *turn_args[3] = {"1000", "200", "1000"};
    const char *limit_args[2] = {"200", "4000"};
    uint32_t i;

    (void)snprintf(version_str, sizeof(version_str), "%lu",
                   (unsigned long)version);
    v_args[0] = version_str;
    if (test_cmd_ok("RESET", NULL, 0U) != 0 ||
        test_cmd_ok("SET_VERSION", v_args, 1U) != 0 ||
        test_cmd_ok("SET_MAP", map_args, 4U) != 0 ||
        test_cmd_ok("SET_SIGNS", sign_args, 8U) != 0) {
        return 1;
    }
    for (i = 0U; i < 4U; i++) {
        char wheel_str[8];
        const char *wheel_args[5];
        (void)snprintf(wheel_str, sizeof(wheel_str), "%lu",
                       (unsigned long)i);
        wheel_args[0] = wheel_str;
        wheel_args[1] = "5000";
        wheel_args[2] = "200";
        wheel_args[3] = "0";
        wheel_args[4] = "0";
        if (test_cmd_ok("SET_WHEEL", wheel_args, 5U) != 0) {
            return 1;
        }
    }
    if (test_cmd_ok("SET_TURN", turn_args, 3U) != 0 ||
        test_cmd_ok("SET_LIMITS", limit_args, 2U) != 0 ||
        test_cmd("CHECK", NULL, 0U, "1|1|0", NULL) != 0) {
        return 1;
    }
    return 0;
}

extern void EXINT0_IRQHandler(void);
extern void EXINT2_IRQHandler(void);
extern void EXINT9_5_IRQHandler(void);
extern void EXINT15_10_IRQHandler(void);

static inline void test_inject_physical(uint8_t channel, int32_t steps)
{
    gpio_type *port_a;
    gpio_type *port_b;
    uint16_t pin_a;
    uint16_t pin_b;
    uint32_t line;
    void (*handler)(void);
    bool positive = steps >= 0;
    uint32_t count = (uint32_t)(positive ? steps : -steps);
    uint32_t i;

    switch (channel) {
        case 0U:
            port_a = GPIOA;
            port_b = GPIOA;
            pin_a = GPIO_PINS_2;
            pin_b = GPIO_PINS_3;
            line = EXINT_LINE_2;
            handler = EXINT2_IRQHandler;
            break;
        case 1U:
            port_a = GPIOB;
            port_b = GPIOB;
            pin_a = GPIO_PINS_0;
            pin_b = GPIO_PINS_1;
            line = EXINT_LINE_0;
            handler = EXINT0_IRQHandler;
            break;
        case 2U:
            port_a = GPIOB;
            port_b = GPIOB;
            pin_a = GPIO_PINS_13;
            pin_b = GPIO_PINS_12;
            line = EXINT_LINE_13;
            handler = EXINT15_10_IRQHandler;
            break;
        default:
            port_a = GPIOB;
            port_b = GPIOB;
            pin_a = GPIO_PINS_9;
            pin_b = GPIO_PINS_8;
            line = EXINT_LINE_9;
            handler = EXINT9_5_IRQHandler;
            break;
    }
    if (positive) {
        stub_gpio_set_input(port_a, pin_a, false);
        stub_gpio_set_input(port_b, pin_b, false);
    } else {
        stub_gpio_set_input(port_a, pin_a, true);
        stub_gpio_set_input(port_b, pin_b, false);
    }
    for (i = 0U; i < count; i++) {
        stub_exint_set_flag(line);
        handler();
    }
}

static inline void test_inject_logical(const int32_t logical[4])
{
    calibration_state_t cal;
    calibration_get_state(&cal);
    for (uint32_t i = 0U; i < 4U; i++) {
        uint8_t channel = (uint8_t)(cal.wheel_map[i] - 1U);
        int32_t physical = logical[i] * (int32_t)cal.encoder_sign[i];
        test_inject_physical(channel, physical);
    }
}

static inline void test_inject_logical_preserve_stubs(const int32_t logical[4])
{
    test_inject_logical(logical);
}

static inline void test_advance_ticks(uint32_t ticks)
{
    stub_os_advance_ticks(ticks);
}

static inline void test_advance_ms(uint32_t ms)
{
    uint32_t hz = osKernelGetTickFreq();
    uint32_t ticks = (uint32_t)(((uint64_t)ms * (uint64_t)hz) / 1000ULL);
    test_advance_ticks(ticks);
}

static inline void test_step_ticks(uint32_t ticks)
{
    test_advance_ticks(ticks);
    (void)motion_control_step();
}

static inline void test_step_ms(uint32_t ms)
{
    test_advance_ms(ms);
    (void)motion_control_step();
}

#endif
