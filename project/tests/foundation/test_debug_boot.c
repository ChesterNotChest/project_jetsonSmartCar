/*
 * Debug-build boot diagnostics test.
 *
 * Compiled with -DROUTE_CAR_TEST_HOOKS to exercise the diagnostic mapping to
 * ROUTE_CAR_DEBUG=1. Verifies bounded stage begin/end lines, always-on
 * failure stage/error/resource-mask line, and the system snapshot read by
 * DEBUG GET BOOT/THREADS/MEMORY.
 */
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "board_init.h"
#include "platform/route_car_debug.h"
#include "route_car_main.h"
#include "route_car_resources.h"
#include "stubs.h"

#if !ROUTE_CAR_DEBUG
#error "diagnostic mapping must enable ROUTE_CAR_DEBUG"
#endif

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                         \
        }                                                                     \
    } while (0)

static int g_motion_fail;

int route_car_motion_init(void)
{
    return g_motion_fail ? -1 : 0;
}

int route_car_calibration_restore(void)
{
    return 0;
}

int route_car_serial_init(void)
{
    return 0;
}

int route_car_sampling_init(void)
{
    return 0;
}

void route_car_motion_step(void)
{
}

static void prepare_stub(void)
{
    stub_reset_all();
    stub_uart_set_auto_tx(1U);
    stub_os_set_heap(0x14000U, 4096U);
    stub_os_set_kernel_state(osKernelInactive);
    stub_set_crm_flags(CRM_POR_RESET_FLAG);
    g_motion_fail = 0;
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
    printf("PASS debug_boot.%s\n", name);
    return 0;
}

static int child_success(void)
{
    route_car_debug_system_t sys;

    prepare_stub();
    RouteCarEntry();
    CHECK(route_car_startup_ok());
    CHECK(route_car_resources_started());
    CHECK(!route_car_resources_failed());
    CHECK(stub_all_motor_pins_low());
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] foundation ready"));
    CHECK(!stub_uart_tx_contains("[ROUTE_CAR] boot fail"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=resources begin"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=resources end rc=0"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=modules begin"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=modules end rc=0"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=uart1 begin"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=uart1 end rc=0"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=motion begin"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=motion end rc=0"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=calibration begin"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=calibration end rc=0"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=serial begin"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=serial end rc=0"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=sampling begin"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=sampling end rc=0"));

    CHECK(route_car_debug_get_system(&sys) == 0);
    CHECK(sys.debug_build == 1U);
    CHECK(sys.boot_ok == 1U);
    CHECK(sys.boot_failed == 0U);
    CHECK(strcmp(sys.boot_stage, "ready") == 0);
    CHECK(strcmp(sys.boot_error, "NONE") == 0);
    CHECK(sys.reset_flags == BOARD_RESET_FLAG_POWER_ON);
    CHECK(strcmp(sys.reset_reason, "POWER_ON") == 0);
    CHECK(sys.threads == ROUTE_CAR_THREAD_COUNT);
    CHECK(sys.queues == ROUTE_CAR_QUEUE_COUNT);
    CHECK(sys.mutexes == ROUTE_CAR_MUTEX_COUNT);
    CHECK(sys.rx_ring_bytes == ROUTE_CAR_RX_RING_BYTES);
    CHECK(sys.tx_ring_bytes == UART1_PORT_TX_RING_BYTES);
    CHECK(sys.resources_initialized);
    CHECK(sys.resources_started);
    CHECK(!sys.resources_failed);
    CHECK(sys.resources_failed_mask == 0U);
    CHECK(sys.heap_valid);
    CHECK(sys.heap_total_bytes == 0x14000U);
    CHECK(sys.heap_used_bytes == 4096U + 3332U);
    CHECK(sys.static_buffer_bytes == ROUTE_CAR_STATIC_BUFFER_BYTES);
    CHECK(sys.ram_limit_bytes == ROUTE_CAR_RAM_LIMIT_BYTES);
    return 0;
}

static int child_resource_failure(void)
{
    route_car_debug_system_t sys;

    prepare_stub();
    stub_os_set_fail_create_at(5U);
    RouteCarEntry();
    CHECK(!route_car_startup_ok());
    CHECK(route_car_resources_failed());
    CHECK(route_car_resources_failed_mask() == (1UL << 4));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] boot fail "));
    CHECK(stub_uart_tx_contains(
        "stage=resources error=RESOURCE_INIT rc=-1 mask=0x00000010"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=resources begin"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=resources end rc=-1"));
    CHECK(!stub_uart_tx_contains("[ROUTE_CAR] stage=modules begin"));
    CHECK(!stub_uart_tx_contains("[ROUTE_CAR] foundation ready"));
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);

    CHECK(route_car_debug_get_system(&sys) == 0);
    CHECK(sys.debug_build == 1U);
    CHECK(sys.boot_ok == 0U);
    CHECK(sys.boot_failed == 1U);
    CHECK(sys.boot_rc == -1);
    CHECK(sys.boot_resource_mask == (1UL << 4));
    CHECK(strcmp(sys.boot_stage, "resources") == 0);
    CHECK(strcmp(sys.boot_error, "RESOURCE_INIT") == 0);
    CHECK(sys.resources_failed);
    CHECK(sys.resources_failed_mask == (1UL << 4));
    CHECK(sys.threads == ROUTE_CAR_THREAD_COUNT);
    CHECK(sys.queues == ROUTE_CAR_QUEUE_COUNT);
    CHECK(sys.mutexes == ROUTE_CAR_MUTEX_COUNT);
    return 0;
}

static int child_module_failure(void)
{
    route_car_debug_system_t sys;

    prepare_stub();
    g_motion_fail = 1;
    RouteCarEntry();
    CHECK(!route_car_startup_ok());
    CHECK(route_car_resources_failed());
    CHECK(route_car_resources_failed_mask() == 0U);
    CHECK(stub_uart_tx_count() > 0U);
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] boot fail "));
    CHECK(stub_uart_tx_contains(
        "stage=modules error=MOTION_INIT rc=-2 mask=0x00000000"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=resources end rc=0"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=modules begin"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=uart1 end rc=0"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=motion begin"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=motion end rc=-2"));
    CHECK(stub_uart_tx_contains("[ROUTE_CAR] stage=modules end rc=-2"));
    CHECK(!stub_uart_tx_contains("[ROUTE_CAR] stage=modules end rc=0"));
    CHECK(!stub_uart_tx_contains("[ROUTE_CAR] stage=sampling begin"));
    CHECK(stub_all_motor_pins_low());
    CHECK(board_led_mode() == BOARD_LED_MODE_FAULT);

    CHECK(route_car_debug_get_system(&sys) == 0);
    CHECK(sys.boot_failed == 1U);
    CHECK(sys.boot_rc == -2);
    CHECK(sys.boot_resource_mask == 0U);
    CHECK(strcmp(sys.boot_stage, "modules") == 0);
    CHECK(strcmp(sys.boot_error, "MOTION_INIT") == 0);
    return 0;
}

int main(void)
{
    int rc = 0;

    rc |= run_child("success_stage_lines_and_snapshot", child_success);
    rc |= run_child("resource_failure_stage_mask", child_resource_failure);
    rc |= run_child("module_failure_stage_error", child_module_failure);
    return rc != 0 ? 1 : 0;
}
