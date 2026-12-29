/*
 * route_car fixed-lifetime resources (shared input for changes 02-05).
 *
 * Threads, queues and mutexes are created once during startup and reused for
 * the whole power cycle. Runtime paths perform no creation, deletion or heap
 * allocation. The exported table is duplicated in
 * route_car_resources.json for build-time verification.
 */
#ifndef ROUTE_CAR_RESOURCES_H
#define ROUTE_CAR_RESOURCES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cmsis_os2.h"
#include "board_init.h"
#include "uart1_port.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ROUTE_CAR_THREAD_STACK_BYTES 4096U
#define ROUTE_CAR_RX_RING_BYTES 1024U
#define ROUTE_CAR_TX_CONTROL_COUNT 8U
#define ROUTE_CAR_TX_CONTROL_MSG_SIZE 256U
#define ROUTE_CAR_TX_TELEMETRY_COUNT 1U
#define ROUTE_CAR_TX_TELEMETRY_MSG_SIZE 256U
#define ROUTE_CAR_SERIAL_CMD_COUNT 16U
#define ROUTE_CAR_SERIAL_CMD_MSG_SIZE 32U
#define ROUTE_CAR_SAMPLE_JOB_COUNT 4U
#define ROUTE_CAR_SAMPLE_JOB_MSG_SIZE 48U
#define ROUTE_CAR_SAMPLE_RESULT_COUNT 4U
#define ROUTE_CAR_SAMPLE_RESULT_MSG_SIZE 48U
#define ROUTE_CAR_THREAD_COUNT 4U
#define ROUTE_CAR_QUEUE_COUNT 5U
#define ROUTE_CAR_MUTEX_COUNT 4U
#define ROUTE_CAR_MOTION_PERIOD_MS 10U

/* Fixed-lifetime RAM budget:
 *   thread stacks       4 x 4096                  = 16384 B
 *   queue payloads      (8+1)*256 + 16*32 + 8*48  =  3200 B
 *   static module bufs  route/sample/protocol/... = 24596 B
 *   bounded debug state protocol 48 + platform 160 =   208 B
 *   static buffers total                            = 24804 B
 * Static module buffers are registered symbol-by-symbol in the separate
 * static buffer table and mirrored in route_car_resources.json so ELF/MAP
 * verification does not rely on a placeholder 12.5 KiB estimate. Lifecycle
 * object creation order (13 objects) is unchanged. */
#define ROUTE_CAR_THREAD_STACK_TOTAL_BYTES \
    (ROUTE_CAR_THREAD_COUNT * ROUTE_CAR_THREAD_STACK_BYTES)
#define ROUTE_CAR_QUEUE_PAYLOAD_TOTAL_BYTES \
    ((ROUTE_CAR_TX_CONTROL_COUNT * ROUTE_CAR_TX_CONTROL_MSG_SIZE) + \
     (ROUTE_CAR_TX_TELEMETRY_COUNT * ROUTE_CAR_TX_TELEMETRY_MSG_SIZE) + \
     (ROUTE_CAR_SERIAL_CMD_COUNT * ROUTE_CAR_SERIAL_CMD_MSG_SIZE) + \
     (ROUTE_CAR_SAMPLE_JOB_COUNT * ROUTE_CAR_SAMPLE_JOB_MSG_SIZE) + \
     (ROUTE_CAR_SAMPLE_RESULT_COUNT * ROUTE_CAR_SAMPLE_RESULT_MSG_SIZE))
#define ROUTE_CAR_STATIC_BUFFER_BYTES 24804U
#define ROUTE_CAR_FIXED_TABLE_BYTES \
    (ROUTE_CAR_THREAD_STACK_TOTAL_BYTES + \
     ROUTE_CAR_QUEUE_PAYLOAD_TOTAL_BYTES + \
     ROUTE_CAR_STATIC_BUFFER_BYTES)
#define ROUTE_CAR_FIXED_BUFFER_BYTES ROUTE_CAR_FIXED_TABLE_BYTES
#define ROUTE_CAR_RAM_LIMIT_BYTES (96UL * 1024UL)

typedef enum {
    ROUTE_CAR_RES_THREAD_MOTION = 0,
    ROUTE_CAR_RES_THREAD_SERIAL_RX_CMD,
    ROUTE_CAR_RES_THREAD_SERIAL_TX,
    ROUTE_CAR_RES_THREAD_SAMPLING,
    ROUTE_CAR_RES_TX_CONTROL_Q,
    ROUTE_CAR_RES_TX_TELEMETRY_SLOT,
    ROUTE_CAR_RES_SERIAL_CMD_Q,
    ROUTE_CAR_RES_SAMPLE_JOB_Q,
    ROUTE_CAR_RES_SAMPLE_RESULT_Q,
    ROUTE_CAR_RES_MUTEX_STATE,
    ROUTE_CAR_RES_MUTEX_RESULT,
    ROUTE_CAR_RES_MUTEX_CALIBRATION,
    ROUTE_CAR_RES_MUTEX_ADC,
    ROUTE_CAR_RES_RX_RING,
    ROUTE_CAR_RES_COUNT
} route_car_resource_id_t;

typedef enum {
    ROUTE_CAR_RESTYPE_THREAD = 0,
    ROUTE_CAR_RESTYPE_QUEUE,
    ROUTE_CAR_RESTYPE_MUTEX,
    ROUTE_CAR_RESTYPE_STATIC_RING,
} route_car_resource_type_t;

typedef struct {
    route_car_resource_id_t id;
    const char *name;
    const char *owner;
    route_car_resource_type_t type;
    uint32_t stack_bytes;
    uint32_t capacity;
    uint32_t item_size;
    int32_t priority;
    const char *storage;
    uint32_t create_order;
} route_car_resource_desc_t;

/* Static fixed buffers are not created at runtime; they are described in a
 * separate table so the 13 lifecycle create_order entries stay unchanged.
 * symbols is a ';'-separated list of "source.c:symbol" tokens identifying the
 * top-level static RAM symbols; nested arrays are counted once in their
 * containing top-level symbol. optional_symbols lists symbols that release
 * -Os builds may optimize away (for example write-only or test-only state);
 * missing optional symbols are allowed while bytes remains the unchanged
 * budget upper bound (symbol sizes plus alignment padding). */
typedef enum {
    ROUTE_CAR_STATIC_BUF_RX_RING = 0,
    ROUTE_CAR_STATIC_BUF_TX_RING,
    ROUTE_CAR_STATIC_BUF_UART_PORT_STATE,
    ROUTE_CAR_STATIC_BUF_MOTION_CONTROL_STATE,
    ROUTE_CAR_STATIC_BUF_MOTION_CALIBRATION_STATE,
    ROUTE_CAR_STATIC_BUF_MOTION_CALIBRATION_DIAG_STATE,
    ROUTE_CAR_STATIC_BUF_MOTION_AUX_STATE,
    ROUTE_CAR_STATIC_BUF_MISSION_SHARED_STATE,
    ROUTE_CAR_STATIC_BUF_MISSION_WORKER_STATE,
    ROUTE_CAR_STATIC_BUF_ROUTE_STAGING,
    ROUTE_CAR_STATIC_BUF_ROUTE_ACTIVE,
    ROUTE_CAR_STATIC_BUF_ROUTE_STORE_STATE,
    ROUTE_CAR_STATIC_BUF_MISSION_HAL_STATE,
    ROUTE_CAR_STATIC_BUF_RESULT_SUMMARY_STATE,
    ROUTE_CAR_STATIC_BUF_RESULT_TRACE,
    ROUTE_CAR_STATIC_BUF_RESULT_SAMPLES,
    ROUTE_CAR_STATIC_BUF_PROTOCOL_CACHE,
    ROUTE_CAR_STATIC_BUF_PROTOCOL_WORK_STATE,
    ROUTE_CAR_STATIC_BUF_PROTOCOL_PORT_TX_MESSAGES,
    ROUTE_CAR_STATIC_BUF_SAMPLING_STATE,
    ROUTE_CAR_STATIC_BUF_PLATFORM_STATE,
    ROUTE_CAR_STATIC_BUF_PLATFORM_RESOURCES_STATE,
    ROUTE_CAR_STATIC_BUF_PROTOCOL_DEBUG_STATE,
    ROUTE_CAR_STATIC_BUF_PLATFORM_DEBUG_STATE,
    ROUTE_CAR_STATIC_BUF_COUNT
} route_car_static_buffer_id_t;

typedef struct {
    route_car_static_buffer_id_t id;
    const char *name;
    const char *owner;
    const char *symbols;
    uint32_t bytes;
    const char *optional_symbols;
} route_car_static_buffer_desc_t;

typedef struct {
    const char *resource;
    const char *pins;
    const char *owner;
    const char *irq;
    const char *vector;
    const char *init_owner;
    const char *purpose;
    /* NVIC priority class where fixed by the platform contract. */
    const char *priority;
    /* Static implementation state; never a claim of hardware verification. */
    const char *status;
} route_car_hw_owner_t;

typedef struct {
    bool valid;
    uint32_t total_bytes;
    uint32_t used_before;
    uint32_t used_after;
    uint32_t free_after;
    uint32_t max_free_node_after;
} route_car_heap_snapshot_t;

static inline uint32_t route_car_ms_to_ticks(uint32_t ms)
{
    uint32_t hz = osKernelGetTickFreq();
    uint64_t ticks;

    if (hz == 0U) {
        return ms;
    }
    ticks = ((uint64_t)ms * (uint64_t)hz + 999ULL) / 1000ULL;
    if (ticks == 0ULL) {
        return 1U;
    }
    return (uint32_t)ticks;
}

const route_car_resource_desc_t *route_car_resources_table(size_t *count);
const route_car_static_buffer_desc_t *route_car_static_buffer_table(
    size_t *count);
uint32_t route_car_static_buffer_total_bytes(void);
const route_car_hw_owner_t *route_car_hw_owner_table(size_t *count);

int route_car_resources_init(void);
void route_car_resources_start(void);
void route_car_resources_abort(void);
bool route_car_resources_initialized(void);
bool route_car_resources_started(void);
bool route_car_resources_failed(void);
uint32_t route_car_resources_failed_mask(void);

void *route_car_resource_handle(route_car_resource_id_t id);
osThreadId_t route_car_motion_thread(void);
osThreadId_t route_car_serial_rx_thread(void);
osThreadId_t route_car_serial_tx_thread(void);
osThreadId_t route_car_sampling_thread(void);
osMessageQueueId_t route_car_tx_control_queue(void);
osMessageQueueId_t route_car_tx_telemetry_queue(void);
osMessageQueueId_t route_car_serial_cmd_queue(void);
osMessageQueueId_t route_car_sample_job_queue(void);
osMessageQueueId_t route_car_sample_result_queue(void);
osMutexId_t route_car_state_mutex(void);
osMutexId_t route_car_result_mutex(void);
osMutexId_t route_car_calibration_mutex(void);
osMutexId_t route_car_adc_mutex(void);

const route_car_heap_snapshot_t *route_car_resources_heap_snapshot(void);

uint32_t route_car_static_ram_budget(uint32_t extra_bytes);
bool route_car_budget_check(uint32_t extra_bytes);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_RESOURCES_H */
