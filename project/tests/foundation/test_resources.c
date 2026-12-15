#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "board_init.h"
#include "route_car_hooks.h"
#include "route_car_resources.h"
#include "stubs.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                         \
        }                                                                     \
    } while (0)

static int g_fail_index;

/* Strong init hooks record module startup order in stub events. */
int route_car_motion_init(void)
{
    stub_record_event(STUB_EVENT_MODULE_INIT_MOTION, 0U, 0U, 0U, 0U);
    return 0;
}

int route_car_serial_init(void)
{
    stub_record_event(STUB_EVENT_MODULE_INIT_SERIAL, 0U, 0U, 0U, 0U);
    return 0;
}

int route_car_sampling_init(void)
{
    stub_record_event(STUB_EVENT_MODULE_INIT_SAMPLING, 0U, 0U, 0U, 0U);
    return 0;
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
    printf("PASS resources.%s\n", name);
    return 0;
}

static int test_table_and_budget(void)
{
    static const char *const names[ROUTE_CAR_RES_COUNT] = {
        "motion", "serial_rx_cmd", "serial_tx", "sampling",
        "tx_control_q", "tx_telemetry_slot", "serial_cmd_q",
        "sample_job_q", "sample_result_q",
        "state_mutex", "result_mutex", "calibration_mutex", "adc_mutex",
        "rx_ring",
    };
    static const char *const owners[ROUTE_CAR_RES_COUNT] = {
        "02/04", "03", "03", "05",
        "03", "03", "03/04", "04/05", "04/05",
        "02/04", "04/05", "02", "05", "01/03",
    };
    const route_car_resource_desc_t *table;
    const route_car_hw_owner_t *hw;
    size_t count = 0;
    size_t hw_count = 0;
    size_t i;
    size_t j;
    bool saw_usart1 = false;
    bool saw_systick = false;

    table = route_car_resources_table(&count);
    CHECK(table != NULL);
    CHECK(count == ROUTE_CAR_RES_COUNT);
    for (i = 0U; i < count; i++) {
        CHECK(table[i].id == (route_car_resource_id_t)i);
        CHECK(strcmp(table[i].name, names[i]) == 0);
        CHECK(strcmp(table[i].owner, owners[i]) == 0);
        CHECK(table[i].create_order == (uint32_t)i + 1U);
        CHECK(table[i].storage != NULL && table[i].storage[0] != '\0');
    }
    for (i = 0U; i < 4U; i++) {
        CHECK(table[i].type == ROUTE_CAR_RESTYPE_THREAD);
        CHECK(table[i].stack_bytes == ROUTE_CAR_THREAD_STACK_BYTES);
        CHECK(table[i].stack_bytes == 2048U);
        CHECK(table[i].priority ==
              (i == 0U ? (int32_t)osPriorityAboveNormal : (int32_t)osPriorityNormal));
    }
    CHECK(table[4].capacity == 8U && table[4].item_size == 256U);
    CHECK(table[5].capacity == 1U && table[5].item_size == 256U);
    CHECK(table[6].capacity == 16U && table[6].item_size == 32U);
    CHECK(table[7].capacity == 4U && table[7].item_size == 48U);
    CHECK(table[8].capacity == 4U && table[8].item_size == 48U);
    CHECK(table[13].type == ROUTE_CAR_RESTYPE_STATIC_RING);
    CHECK(table[13].capacity == 1024U);

    CHECK(ROUTE_CAR_FIXED_TABLE_BYTES == 12416U);
    CHECK(ROUTE_CAR_FIXED_BUFFER_BYTES == 12928U);
    CHECK(route_car_static_ram_budget(0U) == ROUTE_CAR_FIXED_BUFFER_BYTES);
    CHECK(route_car_static_ram_budget(10U) == ROUTE_CAR_FIXED_BUFFER_BYTES + 10U);
    CHECK(route_car_budget_check(0U));
    CHECK(route_car_budget_check(ROUTE_CAR_RAM_LIMIT_BYTES -
                                 ROUTE_CAR_FIXED_BUFFER_BYTES));
    CHECK(!route_car_budget_check(ROUTE_CAR_RAM_LIMIT_BYTES -
                                  ROUTE_CAR_FIXED_BUFFER_BYTES + 1U));
    CHECK(!route_car_budget_check(UINT32_MAX));
    CHECK(route_car_static_ram_budget(UINT32_MAX) == UINT32_MAX);

    hw = route_car_hw_owner_table(&hw_count);
    CHECK(hw != NULL && hw_count == 15U);
    for (i = 0U; i < hw_count; i++) {
        CHECK(hw[i].resource != NULL && hw[i].owner != NULL && hw[i].purpose != NULL);
        if (strcmp(hw[i].resource, "USART1") == 0) {
            CHECK(strstr(hw[i].pins, "PA9") != NULL);
            CHECK(strstr(hw[i].pins, "PA10") != NULL);
            CHECK(strcmp(hw[i].owner, "01/03") == 0);
            CHECK(strcmp(hw[i].vector, "USART1_IRQHandler") == 0);
            saw_usart1 = true;
        }
        if (strstr(hw[i].resource, "SysTick") != NULL) {
            CHECK(strcmp(hw[i].vector, "OsTickHandler") == 0);
            CHECK(strcmp(hw[i].owner, "kernel") == 0);
            saw_systick = true;
        }
        for (j = i + 1U; j < hw_count; j++) {
            if (hw[i].vector[0] != '\0' && hw[j].vector[0] != '\0') {
                CHECK(strcmp(hw[i].vector, hw[j].vector) != 0);
            }
            if (hw[i].irq[0] != '\0' && hw[j].irq[0] != '\0') {
                CHECK(strcmp(hw[i].irq, hw[j].irq) != 0);
            }
        }
    }
    CHECK(saw_usart1 && saw_systick);
    return 0;
}

static int child_success(void)
{
    osThreadAttr_t attr;
    osThreadFunc_t entry;
    void *arg;
    const char *name;
    uint32_t count;
    uint32_t size;
    uint8_t *stacks[4];
    uint32_t i;
    const route_car_heap_snapshot_t *heap;
    uint32_t first_create_event = 0U;
    uint32_t first_module_event = 0U;
    uint32_t create_events = 0U;

    stub_reset_all();
    board_init();
    CHECK(route_car_resources_init() == 0);
    CHECK(route_car_resources_initialized());
    CHECK(!route_car_resources_failed());
    CHECK(route_car_resources_failed_mask() == 0U);
    CHECK(!route_car_resources_started());
    CHECK(stub_os_create_calls() == 13U);
    CHECK(stub_os_thread_count() == 4U);
    CHECK(stub_os_queue_count() == 5U);
    CHECK(stub_os_mutex_count() == 4U);

    for (i = 0U; i < 4U; i++) {
        CHECK(stub_os_thread(i, &attr, &entry, &arg));
        CHECK(entry != NULL);
        CHECK((uintptr_t)arg == (uintptr_t)i);
        CHECK(attr.stack_mem != NULL);
        CHECK(attr.stack_size == 2048U);
        CHECK(((uintptr_t)attr.stack_mem & 7U) == 0U);
        CHECK(attr.cb_mem == NULL && attr.cb_size == 0U);
        stacks[i] = (uint8_t *)attr.stack_mem;
        CHECK(attr.priority ==
              (i == 0U ? osPriorityAboveNormal : osPriorityNormal));
    }
    CHECK(stacks[0] != stacks[1] && stacks[0] != stacks[2] &&
          stacks[0] != stacks[3] && stacks[1] != stacks[2] &&
          stacks[1] != stacks[3] && stacks[2] != stacks[3]);

    CHECK(stub_os_queue(0U, &count, &size, &name));
    CHECK(count == 8U && size == 256U && strcmp(name, "tx_control_q") == 0);
    CHECK(stub_os_queue(1U, &count, &size, &name));
    CHECK(count == 1U && size == 256U && strcmp(name, "tx_telemetry_slot") == 0);
    CHECK(stub_os_queue(2U, &count, &size, &name));
    CHECK(count == 16U && size == 32U && strcmp(name, "serial_cmd_q") == 0);
    CHECK(stub_os_queue(3U, &count, &size, &name));
    CHECK(count == 4U && size == 48U && strcmp(name, "sample_job_q") == 0);
    CHECK(stub_os_queue(4U, &count, &size, &name));
    CHECK(count == 4U && size == 48U && strcmp(name, "sample_result_q") == 0);
    CHECK(osMessageQueueGetCapacity(route_car_tx_control_queue()) == 8U);
    CHECK(osMessageQueueGetMsgSize(route_car_serial_cmd_queue()) == 32U);

    CHECK(stub_os_mutex(0U, &name) && strcmp(name, "state_mutex") == 0);
    CHECK(stub_os_mutex(1U, &name) && strcmp(name, "result_mutex") == 0);
    CHECK(stub_os_mutex(2U, &name) && strcmp(name, "calibration_mutex") == 0);
    CHECK(stub_os_mutex(3U, &name) && strcmp(name, "adc_mutex") == 0);

    CHECK(route_car_motion_thread() == route_car_resource_handle(ROUTE_CAR_RES_THREAD_MOTION));
    CHECK(route_car_serial_rx_thread() == route_car_resource_handle(ROUTE_CAR_RES_THREAD_SERIAL_RX_CMD));
    CHECK(route_car_serial_tx_thread() == route_car_resource_handle(ROUTE_CAR_RES_THREAD_SERIAL_TX));
    CHECK(route_car_sampling_thread() == route_car_resource_handle(ROUTE_CAR_RES_THREAD_SAMPLING));
    CHECK(route_car_tx_control_queue() == route_car_resource_handle(ROUTE_CAR_RES_TX_CONTROL_Q));
    CHECK(route_car_tx_telemetry_queue() == route_car_resource_handle(ROUTE_CAR_RES_TX_TELEMETRY_SLOT));
    CHECK(route_car_serial_cmd_queue() == route_car_resource_handle(ROUTE_CAR_RES_SERIAL_CMD_Q));
    CHECK(route_car_sample_job_queue() == route_car_resource_handle(ROUTE_CAR_RES_SAMPLE_JOB_Q));
    CHECK(route_car_sample_result_queue() == route_car_resource_handle(ROUTE_CAR_RES_SAMPLE_RESULT_Q));
    CHECK(route_car_state_mutex() == route_car_resource_handle(ROUTE_CAR_RES_MUTEX_STATE));
    CHECK(route_car_result_mutex() == route_car_resource_handle(ROUTE_CAR_RES_MUTEX_RESULT));
    CHECK(route_car_calibration_mutex() == route_car_resource_handle(ROUTE_CAR_RES_MUTEX_CALIBRATION));
    CHECK(route_car_adc_mutex() == route_car_resource_handle(ROUTE_CAR_RES_MUTEX_ADC));
    CHECK(route_car_resource_handle(ROUTE_CAR_RES_RX_RING) == NULL);
    for (i = 0U; i < 13U; i++) {
        CHECK(route_car_resource_handle((route_car_resource_id_t)i) != NULL);
    }

    heap = route_car_resources_heap_snapshot();
    CHECK(heap->valid);
    CHECK(heap->total_bytes == 0x14000U);
    CHECK(heap->used_before == 4096U);
    CHECK(heap->used_after == 4096U + 3332U);
    CHECK(heap->free_after == 0x14000U - (4096U + 3332U));
    CHECK(heap->max_free_node_after == heap->free_after / 2U);

    /* Creation order and all motor park writes precede module hooks. */
    for (i = 0U; i < stub_event_count(); i++) {
        const stub_event_t *ev = stub_event_at(i);
        if (ev->type == STUB_EVENT_THREAD_NEW ||
            ev->type == STUB_EVENT_QUEUE_NEW ||
            ev->type == STUB_EVENT_MUTEX_NEW) {
            if (first_create_event == 0U) {
                first_create_event = i + 1U;
            }
            create_events++;
        }
        if (ev->type == STUB_EVENT_MODULE_INIT_MOTION && first_module_event == 0U) {
            first_module_event = i + 1U;
        }
    }
    CHECK(create_events == 13U);
    CHECK(first_create_event > 0U);
    /* Every motor pin was reset low and initialized before first create. */
    {
        bool motor_pins_configured_before_create[8] = {false};
        static const struct { gpio_type *port; uint16_t pin; } pins[8] = {
            {GPIOA, GPIO_PINS_0}, {GPIOA, GPIO_PINS_1},
            {GPIOB, GPIO_PINS_10}, {GPIOB, GPIO_PINS_11},
            {GPIOD, GPIO_PINS_14}, {GPIOD, GPIO_PINS_15},
            {GPIOE, GPIO_PINS_5}, {GPIOE, GPIO_PINS_6},
        };
        for (i = 0U; i + 1U < first_create_event && i < stub_event_count(); i++) {
            const stub_event_t *ev = stub_event_at(i);
            uint32_t j;
            if (ev->type != STUB_EVENT_GPIO_INIT) {
                continue;
            }
            for (j = 0U; j < 8U; j++) {
                if ((uint32_t)stub_gpio_port_index(pins[j].port) == ev->a &&
                    (1U << ev->b) == pins[j].pin &&
                    ev->c == GPIO_MODE_OUTPUT) {
                    motor_pins_configured_before_create[j] = true;
                }
            }
        }
        for (i = 0U; i < 8U; i++) {
            CHECK(motor_pins_configured_before_create[i]);
        }
    }
    CHECK(first_module_event == 0U); /* modules_init not called by resources */

    /* Repeated init must not create or delete anything. */
    {
        void *handles[ROUTE_CAR_RES_COUNT];
        for (i = 0U; i < ROUTE_CAR_RES_COUNT; i++) {
            handles[i] = route_car_resource_handle((route_car_resource_id_t)i);
        }
        CHECK(route_car_resources_init() == 0);
        CHECK(stub_os_create_calls() == 13U);
        CHECK(stub_os_thread_count() == 4U);
        CHECK(stub_os_queue_count() == 5U);
        CHECK(stub_os_mutex_count() == 4U);
        for (i = 0U; i < ROUTE_CAR_RES_COUNT; i++) {
            CHECK(route_car_resource_handle((route_car_resource_id_t)i) == handles[i]);
        }
        CHECK(route_car_resources_heap_snapshot()->used_after == heap->used_after);
    }

    /* Gate opens only on explicit start; repeat start keeps handles. */
    route_car_resources_start();
    CHECK(route_car_resources_started());
    {
        void *motion_handle = route_car_motion_thread();
        route_car_resources_start();
        CHECK(route_car_motion_thread() == motion_handle);
        CHECK(stub_os_create_calls() == 13U);
    }
    return 0;
}

static int child_fail_one(void)
{
    uint32_t k = (uint32_t)g_fail_index;
    route_car_resource_id_t expected_id = (route_car_resource_id_t)(k - 1U);
    uint32_t i;

    stub_reset_all();
    board_init();
    /* Simulate an output that was not yet parked so fail-safe must re-park. */
    gpio_bits_set(GPIOA, GPIO_PINS_0);
    CHECK(!stub_all_motor_pins_low());

    stub_os_set_fail_create_at(k);
    CHECK(route_car_resources_init() != 0);
    CHECK(route_car_resources_initialized());
    CHECK(route_car_resources_failed());
    CHECK(!route_car_resources_started());
    CHECK(route_car_resources_failed_mask() == (1UL << (uint32_t)expected_id));
    CHECK(stub_os_create_calls() == k);
    {
        uint32_t ok = k - 1U;
        uint32_t threads = ok < 4U ? ok : 4U;
        uint32_t queues = ok <= 4U ? 0U : ((ok - 4U) < 5U ? ok - 4U : 5U);
        uint32_t mutexes = ok <= 9U ? 0U : ((ok - 9U) < 4U ? ok - 9U : 4U);
        CHECK(stub_os_thread_count() == threads);
        CHECK(stub_os_queue_count() == queues);
        CHECK(stub_os_mutex_count() == mutexes);
    }
    for (i = 0U; i < (uint32_t)ROUTE_CAR_RES_COUNT; i++) {
        if (i < k - 1U) {
            CHECK(route_car_resource_handle((route_car_resource_id_t)i) != NULL);
        } else {
            CHECK(route_car_resource_handle((route_car_resource_id_t)i) == NULL);
        }
    }
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);
    CHECK(board_led_is_on());

    /* Repeated init after failure returns error and performs no creation. */
    CHECK(route_car_resources_init() != 0);
    CHECK(stub_os_create_calls() == k);
    CHECK(route_car_resources_failed_mask() == (1UL << (uint32_t)expected_id));
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);

    return 0;
}

static int child_abort(void)
{
    stub_reset_all();
    board_init();
    stub_os_set_fail_create_at(0U);
    CHECK(route_car_resources_init() == 0);
    route_car_resources_start();
    CHECK(route_car_resources_started());
    gpio_bits_set(GPIOB, GPIO_PINS_10);
    route_car_resources_abort();
    CHECK(!route_car_resources_started());
    CHECK(route_car_resources_failed());
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);
    CHECK(route_car_resources_init() != 0);
    CHECK(stub_os_create_calls() == 13U);
    return 0;
}

int main(void)
{
    uint32_t k;
    int rc = 0;

    rc |= test_table_and_budget();
    if (rc != 0) {
        fprintf(stderr, "test_resources: table_and_budget failed\n");
        return 1;
    }
    printf("PASS resources.table_and_budget\n");

    rc |= run_child("success_create_order_handles_heap", child_success);
    rc |= run_child("abort_fails_safe", child_abort);
    for (k = 1U; k <= 13U; k++) {
        char name[64];
        g_fail_index = (int)k;
        snprintf(name, sizeof(name), "fail_create_call_%u", k);
        rc |= run_child(name, child_fail_one);
    }
    return rc != 0 ? 1 : 0;
}
