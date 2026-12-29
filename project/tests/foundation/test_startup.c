#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "board_init.h"
#include "route_car_hooks.h"
#include "route_car_main.h"
#include "route_car_resources.h"
#include "stubs.h"
#include "uart1_port.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                         \
        }                                                                     \
    } while (0)

static int g_module_fail;
static uint32_t g_module_init_count;
static uint32_t g_module_init_order[4];
static bool g_gate_open_during_init;
static bool g_tx_during_init;
static uint32_t g_motion_steps;
static int g_fail_index;

static void reset_hook_state(void)
{
    g_module_fail = 0;
    g_module_init_count = 0U;
    memset(g_module_init_order, 0, sizeof(g_module_init_order));
    g_gate_open_during_init = false;
    g_tx_during_init = false;
    g_motion_steps = 0U;
}

static void record_module(int which)
{
    if (g_module_init_count < 4U) {
        g_module_init_order[g_module_init_count] = (uint32_t)which;
    }
    g_module_init_count++;
    if (route_car_resources_started()) {
        g_gate_open_during_init = true;
    }
    if (stub_uart_tx_count() != 0U) {
        g_tx_during_init = true;
    }
}

int route_car_motion_init(void)
{
    record_module(1);
    stub_record_event(STUB_EVENT_MODULE_INIT_MOTION, 0U, 0U, 0U, 0U);
    return g_module_fail == 1 ? -1 : 0;
}

int route_car_serial_init(void)
{
    record_module(2);
    stub_record_event(STUB_EVENT_MODULE_INIT_SERIAL, 0U, 0U, 0U, 0U);
    return g_module_fail == 2 ? -1 : 0;
}

int route_car_calibration_restore(void)
{
    record_module(4);
    return g_module_fail == 4 ? -1 : 0;
}

int route_car_sampling_init(void)
{
    record_module(3);
    stub_record_event(STUB_EVENT_MODULE_INIT_SAMPLING, 0U, 0U, 0U, 0U);
    return g_module_fail == 3 ? -1 : 0;
}

void route_car_motion_step(void)
{
    g_motion_steps++;
}

static int run_child(const char *name, int (*fn)(void))
{
    pid_t pid;
    int status = 0;

    fflush(stdout);
    fflush(stderr);
    pid = fork();
    if (pid < 0) {
        perror("fork");
        return 1;
    }
    if (pid == 0) {
        int rc = fn();
        fflush(stdout);
        fflush(stderr);
        _exit(rc == 0 ? 0 : 1);
    }
    if (waitpid(pid, &status, 0) < 0) {
        perror("waitpid");
        return 1;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "FAIL child %s\n", name);
        return 1;
    }
    printf("PASS startup.%s\n", name);
    return 0;
}

static int test_board_and_heap_helpers(void)
{
    uint32_t i;

    stub_reset_all();
    stub_set_crm_flags(CRM_SW_RESET_FLAG);
    board_init();
    CHECK(board_reset_flags() == BOARD_RESET_FLAG_SOFTWARE);
    CHECK(stub_get_crm_flags() == 0U);
    CHECK(board_reset_reason() == BOARD_RESET_SOFTWARE);
    CHECK(stub_clock_enabled(CRM_IOMUX_PERIPH_CLOCK));
    CHECK(stub_clock_enabled(CRM_GPIOA_PERIPH_CLOCK));
    CHECK(stub_clock_enabled(CRM_GPIOB_PERIPH_CLOCK));
    CHECK(stub_clock_enabled(CRM_GPIOC_PERIPH_CLOCK));
    CHECK(stub_clock_enabled(CRM_GPIOD_PERIPH_CLOCK));
    CHECK(stub_clock_enabled(CRM_GPIOE_PERIPH_CLOCK));
    CHECK(stub_all_motor_pins_low());
    CHECK(stub_gpio_is_configured(GPIOE, GPIO_PINS_9));
    CHECK(stub_gpio_is_configured(GPIOE, GPIO_PINS_10));
    CHECK(stub_gpio_mode(GPIOE, GPIO_PINS_9) == GPIO_MODE_OUTPUT);
    CHECK(stub_gpio_mode(GPIOE, GPIO_PINS_10) == GPIO_MODE_OUTPUT);
    CHECK(!stub_gpio_is_configured(GPIOB, GPIO_PINS_10));
    CHECK(!stub_gpio_is_configured(GPIOB, GPIO_PINS_11));
    /* PC8 startup state contributed by yggdts (origin/ls@960261d). */
    CHECK(stub_gpio_is_configured(GPIOC, GPIO_PINS_8));
    CHECK(stub_gpio_mode(GPIOC, GPIO_PINS_8) == GPIO_MODE_OUTPUT);
    CHECK(stub_gpio_out_type(GPIOC, GPIO_PINS_8) == GPIO_OUTPUT_PUSH_PULL);
    CHECK(stub_gpio_pull(GPIOC, GPIO_PINS_8) == GPIO_PULL_UP);
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_8));
    {
        bool high_before_output = false;
        for (i = 0U; i < stub_event_count(); i++) {
            const stub_event_t *event = stub_event_at(i);
            if (event->type == STUB_EVENT_GPIO_SET && event->a == 2U &&
                (event->b & GPIO_PINS_8) != 0U) {
                high_before_output = true;
            }
            if (event->type == STUB_EVENT_GPIO_INIT && event->a == 2U &&
                event->b == 8U) {
                CHECK(high_before_output);
            }
        }
    }
    CHECK(stub_gpio_is_configured(GPIOC, GPIO_PINS_1));
    CHECK(stub_gpio_mode(GPIOC, GPIO_PINS_1) == GPIO_MODE_OUTPUT);
    CHECK(stub_gpio_out_type(GPIOC, GPIO_PINS_1) == GPIO_OUTPUT_PUSH_PULL);
    CHECK(!stub_gpio_level(GPIOC, GPIO_PINS_1));
    CHECK(board_led_mode() == BOARD_LED_MODE_STANDBY);
    CHECK(!board_led_is_on());

    for (i = 0U; i < 49U; i++) {
        board_led_tick();
    }
    CHECK(!board_led_is_on());
    board_led_tick();
    CHECK(board_led_is_on());
    for (i = 0U; i < 49U; i++) {
        board_led_tick();
    }
    CHECK(board_led_is_on());
    board_led_tick();
    CHECK(!board_led_is_on());

    board_led_set_mode(BOARD_LED_MODE_RUNNING);
    CHECK(board_led_is_on());
    for (i = 0U; i < 500U; i++) {
        board_led_tick();
    }
    CHECK(board_led_is_on());

    board_led_set_mode(BOARD_LED_MODE_FAULT);
    CHECK(board_led_is_on());
    for (i = 0U; i < 9U; i++) {
        board_led_tick();
    }
    CHECK(board_led_is_on());
    board_led_tick();
    CHECK(!board_led_is_on());
    for (i = 0U; i < 10U; i++) {
        board_led_tick();
    }
    CHECK(board_led_is_on());

    /* Park again after motor inputs were driven high (including PE9/PE10). */
    gpio_bits_set(GPIOE, GPIO_PINS_6);
    gpio_bits_set(GPIOE, GPIO_PINS_10);
    board_park_motors();
    CHECK(stub_all_motor_pins_low());

    stub_reset_all();
    stub_set_crm_flags(CRM_POR_RESET_FLAG | CRM_NRST_RESET_FLAG);
    board_init();
    CHECK(board_reset_flags() ==
          (BOARD_RESET_FLAG_POWER_ON | BOARD_RESET_FLAG_PIN));
    CHECK(board_reset_reason() == BOARD_RESET_POWER_ON);

    CHECK(board_heap_range_valid(0x20002000UL, 0x20010000UL,
                                 0x20016000UL, 0x20018000UL,
                                 0x20018000UL));
    CHECK(!board_heap_range_valid(0x1FFF0000UL, 0x20010000UL,
                                  0x20016000UL, 0x20018000UL,
                                  0x20018000UL));
    CHECK(!board_heap_range_valid(0x20002000UL, 0x20002000UL,
                                  0x20016000UL, 0x20018000UL,
                                  0x20018000UL));
    CHECK(!board_heap_range_valid(0x20002000UL, 0x20017000UL,
                                  0x20016000UL, 0x20018000UL,
                                  0x20018000UL));
    CHECK(!board_heap_range_valid(0x20002000UL, 0x20010000UL,
                                  0x20018000UL, 0x20018000UL,
                                  0x20018000UL));
    CHECK(!board_heap_range_valid(0x20002000UL, 0x20010000UL,
                                  0x20016000UL, 0x20019000UL,
                                  0x20018000UL));
    CHECK(board_check_linker_heap());
    return 0;
}

static int child_startup_success(void)
{
    osThreadAttr_t attr;
    osThreadFunc_t motion_entry;
    void *motion_arg;
    route_car_heap_snapshot_t heap;
    uart1_port_stats_t uart;
    uint32_t create_calls;
    uint32_t tx_count;
    uint32_t i;
    uint32_t first_create = 0U;
    uint32_t last_create = 0U;
    uint32_t first_module = 0U;
    uint32_t motor_pin_events = 0U;
    jmp_buf env;
    uint32_t steps_before;

    stub_reset_all();
    stub_set_crm_flags(CRM_POR_RESET_FLAG | CRM_NRST_RESET_FLAG);
    stub_os_set_heap(0x14000U, 4096U);
    stub_uart_set_auto_tx(1U);
    stub_os_set_kernel_state(osKernelInactive);
    stub_os_set_tick(100U);
    reset_hook_state();

    RouteCarEntry();
    CHECK(route_car_startup_ok());
    CHECK(route_car_resources_initialized());
    CHECK(route_car_resources_started());
    CHECK(!route_car_resources_failed());
    CHECK(route_car_resources_failed_mask() == 0U);
    CHECK(g_module_init_count == 4U);
    CHECK(g_module_init_order[0] == 1U);
    CHECK(g_module_init_order[1] == 4U);
    CHECK(g_module_init_order[2] == 2U);
    CHECK(g_module_init_order[3] == 3U);
    CHECK(!g_gate_open_during_init);
    CHECK(!g_tx_during_init);
    CHECK(g_motion_steps == 0U);

    CHECK(stub_os_create_calls() == 13U);
    CHECK(stub_os_thread_count() == 4U);
    CHECK(stub_os_queue_count() == 5U);
    CHECK(stub_os_mutex_count() == 4U);
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_STANDBY);
    CHECK(!board_led_is_on());
    CHECK(!stub_gpio_level(GPIOC, GPIO_PINS_1));
    CHECK(board_reset_flags() == (BOARD_RESET_FLAG_POWER_ON | BOARD_RESET_FLAG_PIN));
    CHECK(board_reset_reason() == BOARD_RESET_POWER_ON);

    heap = *route_car_resources_heap_snapshot();
    CHECK(heap.valid);
    CHECK(heap.total_bytes == 0x14000U);
    CHECK(heap.used_before == 4096U);
    CHECK(heap.used_after == 4096U + 3332U);
    CHECK(heap.free_after == 0x14000U - (4096U + 3332U));

    uart1_port_get_stats(&uart);
    tx_count = stub_uart_tx_count();
    CHECK(tx_count > 0U);
    CHECK(uart.tx_errors == 0U);
    CHECK(uart.tx_completed == tx_count);
    CHECK(stub_uart_tx_contains("[ROUTE_CAR]"));
    CHECK(stub_uart_tx_contains("foundation ready"));
    CHECK(!stub_uart_irq_enabled(USART_TDC_INT));

    /* Ordering: all motor pin configuration precedes creation, creation
     * precedes module init, module init precedes banner transmission. */
    for (i = 0U; i < stub_event_count(); i++) {
        const stub_event_t *ev = stub_event_at(i);
        if (ev->type == STUB_EVENT_THREAD_NEW ||
            ev->type == STUB_EVENT_QUEUE_NEW ||
            ev->type == STUB_EVENT_MUTEX_NEW) {
            if (first_create == 0U) {
                first_create = i + 1U;
            }
            last_create = i + 1U;
        }
        if (ev->type == STUB_EVENT_MODULE_INIT_MOTION && first_module == 0U) {
            first_module = i + 1U;
        }
        if (ev->type == STUB_EVENT_GPIO_INIT && ev->c == GPIO_MODE_OUTPUT &&
            ev->a != (uint32_t)stub_gpio_port_index(GPIOC)) {
            motor_pin_events++;
        }
    }
    CHECK(first_create > 0U);
    CHECK(last_create > first_create);
    CHECK(first_module > last_create);
    CHECK(motor_pin_events >= 8U);
    for (i = 0U; i < stub_event_count(); i++) {
        const stub_event_t *ev = stub_event_at(i);
        if (ev->type == STUB_EVENT_GPIO_INIT && ev->c == GPIO_MODE_OUTPUT &&
            ev->a != (uint32_t)stub_gpio_port_index(GPIOC)) {
            CHECK(i + 1U < first_create);
        }
    }

    /* Repeated RouteCarEntry creates nothing and does not re-print banner. */
    create_calls = stub_os_create_calls();
    tx_count = stub_uart_tx_count();
    {
        void *motion_handle = route_car_motion_thread();
        RouteCarEntry();
        CHECK(route_car_startup_ok());
        CHECK(stub_os_create_calls() == create_calls);
        CHECK(route_car_motion_thread() == motion_handle);
        CHECK(stub_uart_tx_count() == tx_count);
        CHECK(g_module_init_count == 4U);
    }

    /* Continuous motion loop: 10 ms period, LED heartbeat, step hook each
     * cycle, no object creation while running. */
    CHECK(stub_os_thread(0U, &attr, &motion_entry, &motion_arg));
    CHECK(strcmp(attr.name, "motion") == 0);
    CHECK(attr.stack_size == ROUTE_CAR_THREAD_STACK_BYTES);
    steps_before = g_motion_steps;
    stub_os_reset_time_counters();
    stub_lock_reset_counters();
    if (setjmp(env) == 0) {
        stub_os_arm_delay_until_jump(&env, 175U);
        motion_entry(motion_arg);
    }
    CHECK(g_motion_steps - steps_before == 175U);
    CHECK(stub_os_delay_until_calls() == 175U);
    CHECK(stub_os_delay_calls() == 0U);
    for (i = 0U; i < 175U; i++) {
        CHECK(stub_os_delay_until_target(i) == 110U + i * 10U);
    }
    CHECK(route_car_resources_started());
    CHECK(stub_os_create_calls() == 13U);
    CHECK(route_car_motion_thread() == route_car_resource_handle(ROUTE_CAR_RES_THREAD_MOTION));
    CHECK(board_led_mode() == BOARD_LED_MODE_STANDBY);
    CHECK(board_led_is_on());
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_1));
    CHECK(stub_lock_depth() == 0U);
    return 0;
}

static int child_fail_create(void)
{
    uint32_t k = (uint32_t)g_fail_index;
    uint32_t expected_id = k - 1U;
    osThreadAttr_t attr;
    osThreadFunc_t motion_entry;
    void *motion_arg;
    char expected_log[96];
    uint32_t tx_after_fail;

    stub_reset_all();
    stub_uart_set_auto_tx(1U);
    stub_os_set_heap(0x14000U, 4096U);
    reset_hook_state();
    stub_os_set_fail_create_at(k);

    RouteCarEntry();
    CHECK(!route_car_startup_ok());
    CHECK(!route_car_resources_started());
    CHECK(route_car_resources_initialized());
    CHECK(route_car_resources_failed());
    CHECK(route_car_resources_failed_mask() == (1UL << expected_id));
    CHECK(stub_os_create_calls() == k);
    CHECK(g_module_init_count == 0U);
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);
    CHECK(board_led_is_on());
    CHECK(stub_gpio_level(GPIOC, GPIO_PINS_1));
    snprintf(expected_log, sizeof(expected_log),
             "stage=resources error=RESOURCE_INIT rc=-1 mask=0x%08lX",
             (unsigned long)(1UL << expected_id));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] boot fail"));
    CHECK(stub_uart_tx_contains(expected_log));
    tx_after_fail = stub_uart_tx_count();

    /* Repeated entry keeps failure state and creates nothing new. */
    RouteCarEntry();
    CHECK(!route_car_startup_ok());
    CHECK(stub_os_create_calls() == k);
    CHECK(route_car_resources_failed_mask() == (1UL << expected_id));
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);
    CHECK(stub_uart_tx_count() == tx_after_fail);

    if (k > 1U) {
        /* Motion thread exists; scheduler entry must stay in safe fault loop,
         * park motors and blink FAULT at 5 Hz without calling the motion hook. */
        CHECK(stub_os_thread(0U, &attr, &motion_entry, &motion_arg));
        gpio_bits_set(GPIOA, GPIO_PINS_0);
        stub_os_reset_time_counters();
        stub_lock_reset_counters();
        {
            jmp_buf env;
            if (setjmp(env) == 0) {
                stub_os_arm_delay_jump(&env, 25U);
                motion_entry(motion_arg);
            }
        }
        CHECK(stub_os_delay_calls() == 25U);
        CHECK(g_motion_steps == 0U);
        CHECK(stub_all_motor_pins_low());
        CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);
        CHECK(board_led_is_on());
        CHECK(stub_gpio_level(GPIOC, GPIO_PINS_1));
        CHECK(stub_os_create_calls() == k);
    }
    return 0;
}

static int child_fail_module(void)
{
    osThreadAttr_t attr;
    osThreadFunc_t motion_entry;
    void *motion_arg;
    uint32_t expected_calls = g_fail_index == 1 ? 1U :
                              g_fail_index == 4 ? 2U :
                              (uint32_t)g_fail_index + 1U;
    static const char *const module_error[5] = {
        "", "MOTION_INIT", "SERIAL_INIT", "SAMPLING_INIT", "CALIBRATION_INIT",
    };
    static const int module_rc[5] = {0, -2, -3, -4, -5};
    char expected_log[96];
    uint32_t tx_after_fail;

    stub_reset_all();
    stub_uart_set_auto_tx(1U);
    stub_os_set_heap(0x14000U, 4096U);
    reset_hook_state();
    g_module_fail = g_fail_index;

    RouteCarEntry();
    CHECK(!route_car_startup_ok());
    CHECK(!route_car_resources_started());
    CHECK(route_car_resources_initialized());
    CHECK(route_car_resources_failed());
    CHECK(route_car_resources_failed_mask() == 0U);
    CHECK(stub_os_create_calls() == 13U);
    CHECK(g_module_init_count == expected_calls);
    CHECK(stub_uart_tx_count() > 0U);
    snprintf(expected_log, sizeof(expected_log),
             "stage=modules error=%s rc=%d mask=0x%08lX",
             module_error[g_fail_index], module_rc[g_fail_index], 0UL);
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] boot fail"));
    CHECK(stub_uart_tx_contains(expected_log));
    tx_after_fail = stub_uart_tx_count();
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);
    CHECK(board_led_is_on());

    CHECK(stub_os_thread(0U, &attr, &motion_entry, &motion_arg));
    CHECK(strcmp(attr.name, "motion") == 0);
    gpio_bits_set(GPIOE, GPIO_PINS_10);
    stub_os_reset_time_counters();
    {
        jmp_buf env;
        if (setjmp(env) == 0) {
            stub_os_arm_delay_jump(&env, 25U);
            motion_entry(motion_arg);
        }
    }
    CHECK(stub_os_delay_calls() == 25U);
    CHECK(g_motion_steps == 0U);
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);
    CHECK(board_led_is_on());
    CHECK(stub_os_create_calls() == 13U);
    CHECK(stub_uart_tx_count() == tx_after_fail);
    return 0;
}

int main(void)
{
    uint32_t k;
    int rc = 0;

    if (test_board_and_heap_helpers() != 0) {
        fprintf(stderr, "test_startup: board_and_heap_helpers failed\n");
        return 1;
    }
    printf("PASS startup.board_and_heap_helpers\n");

    rc |= run_child("success_startup_periodic", child_startup_success);
    for (k = 1U; k <= 13U; k++) {
        char name[64];
        g_fail_index = (int)k;
        snprintf(name, sizeof(name), "fail_create_call_%u", k);
        rc |= run_child(name, child_fail_create);
    }
    for (k = 1U; k <= 4U; k++) {
        char name[64];
        g_fail_index = (int)k;
        snprintf(name, sizeof(name), "fail_module_init_%u", k);
        rc |= run_child(name, child_fail_module);
    }
    return rc != 0 ? 1 : 0;
}
