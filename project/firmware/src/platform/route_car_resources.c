#include "route_car_resources.h"

#include <string.h>

#include "route_car_hooks.h"
#include "los_memory.h"

extern unsigned int __heap_start;

/* Static thread stacks: LiteOS-M CMSIS osThreadNew honors attr.stack_mem. */
static uint8_t s_motion_stack[ROUTE_CAR_THREAD_STACK_BYTES] __attribute__((aligned(8)));
static uint8_t s_serial_rx_stack[ROUTE_CAR_THREAD_STACK_BYTES] __attribute__((aligned(8)));
static uint8_t s_serial_tx_stack[ROUTE_CAR_THREAD_STACK_BYTES] __attribute__((aligned(8)));
static uint8_t s_sampling_stack[ROUTE_CAR_THREAD_STACK_BYTES] __attribute__((aligned(8)));

static const route_car_resource_desc_t s_resource_table[ROUTE_CAR_RES_COUNT] = {
    {ROUTE_CAR_RES_THREAD_MOTION, "motion", "02/04",
     ROUTE_CAR_RESTYPE_THREAD, 2048U, 1U, 0U, (int32_t)osPriorityAboveNormal,
     "static stack_mem s_motion_stack", 1U},
    {ROUTE_CAR_RES_THREAD_SERIAL_RX_CMD, "serial_rx_cmd", "03",
     ROUTE_CAR_RESTYPE_THREAD, 2048U, 1U, 0U, (int32_t)osPriorityNormal,
     "static stack_mem s_serial_rx_stack", 2U},
    {ROUTE_CAR_RES_THREAD_SERIAL_TX, "serial_tx", "03",
     ROUTE_CAR_RESTYPE_THREAD, 2048U, 1U, 0U, (int32_t)osPriorityNormal,
     "static stack_mem s_serial_tx_stack", 3U},
    {ROUTE_CAR_RES_THREAD_SAMPLING, "sampling", "05",
     ROUTE_CAR_RESTYPE_THREAD, 2048U, 1U, 0U, (int32_t)osPriorityNormal,
     "static stack_mem s_sampling_stack", 4U},
    {ROUTE_CAR_RES_TX_CONTROL_Q, "tx_control_q", "03",
     ROUTE_CAR_RESTYPE_QUEUE, 0U, 8U, 256U, 0,
     "LiteOS-M queue data allocated once at startup; fixed lifetime", 5U},
    {ROUTE_CAR_RES_TX_TELEMETRY_SLOT, "tx_telemetry_slot", "03",
     ROUTE_CAR_RESTYPE_QUEUE, 0U, 1U, 256U, 0,
     "LiteOS-M queue data allocated once at startup; fixed lifetime", 6U},
    {ROUTE_CAR_RES_SERIAL_CMD_Q, "serial_cmd_q", "03/04",
     ROUTE_CAR_RESTYPE_QUEUE, 0U, 16U, 32U, 0,
     "LiteOS-M queue data allocated once at startup; fixed lifetime", 7U},
    {ROUTE_CAR_RES_SAMPLE_JOB_Q, "sample_job_q", "04/05",
     ROUTE_CAR_RESTYPE_QUEUE, 0U, 4U, 48U, 0,
     "LiteOS-M queue data allocated once at startup; fixed lifetime", 8U},
    {ROUTE_CAR_RES_SAMPLE_RESULT_Q, "sample_result_q", "04/05",
     ROUTE_CAR_RESTYPE_QUEUE, 0U, 4U, 48U, 0,
     "LiteOS-M queue data allocated once at startup; fixed lifetime", 9U},
    {ROUTE_CAR_RES_MUTEX_STATE, "state_mutex", "02/04",
     ROUTE_CAR_RESTYPE_MUTEX, 0U, 1U, 0U, 0,
     "LiteOS-M kernel mutex control block array", 10U},
    {ROUTE_CAR_RES_MUTEX_RESULT, "result_mutex", "04/05",
     ROUTE_CAR_RESTYPE_MUTEX, 0U, 1U, 0U, 0,
     "LiteOS-M kernel mutex control block array", 11U},
    {ROUTE_CAR_RES_MUTEX_CALIBRATION, "calibration_mutex", "02",
     ROUTE_CAR_RESTYPE_MUTEX, 0U, 1U, 0U, 0,
     "LiteOS-M kernel mutex control block array", 12U},
    {ROUTE_CAR_RES_MUTEX_ADC, "adc_mutex", "05",
     ROUTE_CAR_RESTYPE_MUTEX, 0U, 1U, 0U, 0,
     "LiteOS-M kernel mutex control block array", 13U},
    {ROUTE_CAR_RES_RX_RING, "rx_ring", "01/03",
     ROUTE_CAR_RESTYPE_STATIC_RING, 0U, 1024U, 1U, 0,
     "serial/uart1_port.c s_rx_ring[1024]", 14U},
};

static const route_car_hw_owner_t s_hw_owner_table[] = {
    {"TMR2 CH1/CH2", "PA0,PA1", "02", "", "", "motor",
     "M1 PWM (PWM mode B, active low)"},
    {"TMR2 CH3/CH4", "PB10,PB11", "02", "", "", "motor",
     "M2 PWM (shared TMR2, CCTRL 0x1111)"},
    {"TMR4 CH3/CH4", "PD14,PD15", "02", "", "", "motor",
     "M3 PWM (CCTRL 0x1100)"},
    {"TMR9 CH1/CH2", "PE5,PE6", "02", "", "", "motor",
     "M4 PWM (CCTRL 0x0011)"},
    {"EXINT2 encoder M1", "PA2,PA3", "02", "EXINT2", "EXINT2_IRQHandler",
     "encoder", "M1 encoder EXINT2 vector"},
    {"EXINT0 encoder M2", "PB0,PB1", "02", "EXINT0", "EXINT0_IRQHandler",
     "encoder", "M2 encoder EXINT0 vector"},
    {"EXINT15_10 encoder M3", "PB13,PB12", "02", "EXINT15_10",
     "EXINT15_10_IRQHandler", "encoder", "M3 encoder EXINT15_10 vector"},
    {"EXINT9_5 encoder M4", "PB9,PB8", "02", "EXINT9_5",
     "EXINT9_5_IRQHandler", "encoder", "M4 encoder EXINT9_5 vector"},
    {"USART1", "PA9,PA10", "01/03", "USART1", "USART1_IRQHandler",
     "uart1_port", "CH340 bidirectional command/result 115200 8N1"},
    {"ADC2_IN4 MQ-2", "PA4", "05", "", "", "sensor_adc",
     "MQ-2 gas ADC2 channel 4"},
    {"ADC2_IN6 PM2.5", "PA6", "05", "", "", "sensor_adc",
     "PM2.5 ADC2 channel 6"},
    {"PC8 PM2.5 LED", "PC8", "05", "", "", "sensor_adc",
     "PM2.5 LED pulse drive"},
    {"PC1", "PC1", "01", "", "", "board_init", "status LED"},
    {"TMR3", "", "05", "", "", "sensor_adc",
     "PM2.5 pulse timing, internal 1 MHz, no pin mux"},
    {"SysTick / LiteOS tick", "", "kernel", "SysTick", "OsTickHandler",
     "kernel", "1000 Hz LiteOS tick and monotonic time"},
};

typedef struct {
    void *handles[ROUTE_CAR_RES_COUNT];
    uint32_t failed_mask;
    bool initialized;
    bool failed;
    bool gate_open;
    route_car_heap_snapshot_t heap;
} route_car_resource_state_t;

static route_car_resource_state_t s_state;

static uint8_t *thread_stack_for(route_car_resource_id_t id)
{
    switch (id) {
        case ROUTE_CAR_RES_THREAD_MOTION:
            return s_motion_stack;
        case ROUTE_CAR_RES_THREAD_SERIAL_RX_CMD:
            return s_serial_rx_stack;
        case ROUTE_CAR_RES_THREAD_SERIAL_TX:
            return s_serial_tx_stack;
        case ROUTE_CAR_RES_THREAD_SAMPLING:
            return s_sampling_stack;
        default:
            return NULL;
    }
}

static bool capture_heap(uint32_t *used, uint32_t *total, uint32_t *max_free)
{
    LOS_MEM_POOL_STATUS status;
    uint32_t pool_total;

    memset(&status, 0, sizeof(status));
    if (LOS_MemInfoGet((void *)(uintptr_t)&__heap_start, &status) != 0U) {
        return false;
    }
    pool_total = LOS_MemPoolSizeGet((const void *)(uintptr_t)&__heap_start);
    if (pool_total == 0U) {
        pool_total = status.totalUsedSize + status.totalFreeSize;
    }
    *used = status.totalUsedSize;
    *total = pool_total;
    *max_free = status.maxFreeNodeSize;
    return true;
}

static void failed_safe_state(void)
{
    board_park_motors();
    board_led_set_mode(BOARD_LED_MODE_FAULT);
}

static void route_car_failed_thread_loop(route_car_resource_id_t id)
{
    const uint32_t ticks = route_car_ms_to_ticks(ROUTE_CAR_MOTION_PERIOD_MS);

    for (;;) {
        board_park_motors();
        if (id == ROUTE_CAR_RES_THREAD_MOTION) {
            board_led_tick();
        }
        osDelay(ticks);
    }
}

static void route_car_motion_thread_loop(void)
{
    const uint32_t period = route_car_ms_to_ticks(ROUTE_CAR_MOTION_PERIOD_MS);
    uint32_t next = osKernelGetTickCount() + period;

    for (;;) {
        route_car_motion_step();
        board_led_tick();
        (void)osDelayUntil(next);
        next += period;
    }
}

static void route_car_thread_entry(void *arg)
{
    route_car_resource_id_t id = (route_car_resource_id_t)(uintptr_t)arg;

    while (!s_state.gate_open) {
        if (s_state.failed) {
            route_car_failed_thread_loop(id);
            return;
        }
        osDelay(route_car_ms_to_ticks(ROUTE_CAR_MOTION_PERIOD_MS));
    }

    switch (id) {
        case ROUTE_CAR_RES_THREAD_MOTION:
            route_car_motion_thread_loop();
            break;
        case ROUTE_CAR_RES_THREAD_SERIAL_RX_CMD:
            route_car_serial_rx_thread_body();
            break;
        case ROUTE_CAR_RES_THREAD_SERIAL_TX:
            route_car_serial_tx_thread_body();
            break;
        case ROUTE_CAR_RES_THREAD_SAMPLING:
            route_car_sampling_thread_body();
            break;
        default:
            break;
    }

    for (;;) {
        osDelay(route_car_ms_to_ticks(100U));
    }
}

static bool create_resource(const route_car_resource_desc_t *desc)
{
    void *handle = NULL;

    if (desc->type == ROUTE_CAR_RESTYPE_STATIC_RING) {
        return (desc->capacity == UART1_PORT_RX_RING_BYTES) &&
               (UART1_PORT_RX_RING_BYTES == ROUTE_CAR_RX_RING_BYTES);
    }

    if (desc->type == ROUTE_CAR_RESTYPE_THREAD) {
        osThreadAttr_t attr;
        memset(&attr, 0, sizeof(attr));
        attr.name = desc->name;
        attr.stack_mem = thread_stack_for(desc->id);
        attr.stack_size = desc->stack_bytes;
        attr.priority = (osPriority_t)desc->priority;
        if (attr.stack_mem == NULL) {
            return false;
        }
        handle = (void *)osThreadNew(route_car_thread_entry,
                                     (void *)(uintptr_t)desc->id, &attr);
        if (handle == NULL) {
            return false;
        }
    } else if (desc->type == ROUTE_CAR_RESTYPE_QUEUE) {
        osMessageQueueAttr_t attr;
        memset(&attr, 0, sizeof(attr));
        attr.name = desc->name;
        handle = (void *)osMessageQueueNew(desc->capacity, desc->item_size, &attr);
        if (handle == NULL) {
            return false;
        }
    } else if (desc->type == ROUTE_CAR_RESTYPE_MUTEX) {
        osMutexAttr_t attr;
        memset(&attr, 0, sizeof(attr));
        attr.name = desc->name;
        handle = (void *)osMutexNew(&attr);
        if (handle == NULL) {
            return false;
        }
    } else {
        return false;
    }

    s_state.handles[desc->id] = handle;
    return true;
}

int route_car_resources_init(void)
{
    size_t i;
    uint32_t used_before = 0U;
    uint32_t used_after = 0U;
    uint32_t total = 0U;
    uint32_t max_free = 0U;
    bool before_ok;

    if (s_state.initialized) {
        return s_state.failed ? -1 : 0;
    }
    if (s_state.failed) {
        return -1;
    }

    s_state.initialized = true;
    s_state.failed = false;
    s_state.gate_open = false;
    s_state.failed_mask = 0U;
    memset(&s_state.heap, 0, sizeof(s_state.heap));
    memset(s_state.handles, 0, sizeof(s_state.handles));

    before_ok = capture_heap(&used_before, &total, &max_free);
    s_state.heap.used_before = before_ok ? used_before : 0U;
    s_state.heap.total_bytes = total;

    for (i = 0U; i < ROUTE_CAR_RES_COUNT; i++) {
        const route_car_resource_desc_t *desc = &s_resource_table[i];
        if (!create_resource(desc)) {
            s_state.failed = true;
            s_state.failed_mask = (1UL << (uint32_t)desc->id);
            s_state.gate_open = false;
            failed_safe_state();
            return -1;
        }
    }

    if (capture_heap(&used_after, &total, &max_free)) {
        s_state.heap.valid = true;
        s_state.heap.total_bytes = total;
        s_state.heap.used_after = used_after;
        s_state.heap.free_after = (total >= used_after) ? (total - used_after) : 0U;
        s_state.heap.max_free_node_after = max_free;
    } else {
        s_state.heap.valid = false;
    }
    return 0;
}

void route_car_resources_start(void)
{
    if (!s_state.initialized || s_state.failed) {
        return;
    }
    s_state.gate_open = true;
}

void route_car_resources_abort(void)
{
    s_state.failed = true;
    s_state.gate_open = false;
    failed_safe_state();
}

bool route_car_resources_initialized(void)
{
    return s_state.initialized;
}

bool route_car_resources_started(void)
{
    return s_state.gate_open;
}

bool route_car_resources_failed(void)
{
    return s_state.failed;
}

uint32_t route_car_resources_failed_mask(void)
{
    return s_state.failed_mask;
}

const route_car_resource_desc_t *route_car_resources_table(size_t *count)
{
    if (count != NULL) {
        *count = ROUTE_CAR_RES_COUNT;
    }
    return s_resource_table;
}

const route_car_hw_owner_t *route_car_hw_owner_table(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(s_hw_owner_table) / sizeof(s_hw_owner_table[0]);
    }
    return s_hw_owner_table;
}

void *route_car_resource_handle(route_car_resource_id_t id)
{
    if ((uint32_t)id >= (uint32_t)ROUTE_CAR_RES_COUNT) {
        return NULL;
    }
    return s_state.handles[id];
}

osThreadId_t route_car_motion_thread(void)
{
    return (osThreadId_t)s_state.handles[ROUTE_CAR_RES_THREAD_MOTION];
}

osThreadId_t route_car_serial_rx_thread(void)
{
    return (osThreadId_t)s_state.handles[ROUTE_CAR_RES_THREAD_SERIAL_RX_CMD];
}

osThreadId_t route_car_serial_tx_thread(void)
{
    return (osThreadId_t)s_state.handles[ROUTE_CAR_RES_THREAD_SERIAL_TX];
}

osThreadId_t route_car_sampling_thread(void)
{
    return (osThreadId_t)s_state.handles[ROUTE_CAR_RES_THREAD_SAMPLING];
}

osMessageQueueId_t route_car_tx_control_queue(void)
{
    return (osMessageQueueId_t)s_state.handles[ROUTE_CAR_RES_TX_CONTROL_Q];
}

osMessageQueueId_t route_car_tx_telemetry_queue(void)
{
    return (osMessageQueueId_t)s_state.handles[ROUTE_CAR_RES_TX_TELEMETRY_SLOT];
}

osMessageQueueId_t route_car_serial_cmd_queue(void)
{
    return (osMessageQueueId_t)s_state.handles[ROUTE_CAR_RES_SERIAL_CMD_Q];
}

osMessageQueueId_t route_car_sample_job_queue(void)
{
    return (osMessageQueueId_t)s_state.handles[ROUTE_CAR_RES_SAMPLE_JOB_Q];
}

osMessageQueueId_t route_car_sample_result_queue(void)
{
    return (osMessageQueueId_t)s_state.handles[ROUTE_CAR_RES_SAMPLE_RESULT_Q];
}

osMutexId_t route_car_state_mutex(void)
{
    return (osMutexId_t)s_state.handles[ROUTE_CAR_RES_MUTEX_STATE];
}

osMutexId_t route_car_result_mutex(void)
{
    return (osMutexId_t)s_state.handles[ROUTE_CAR_RES_MUTEX_RESULT];
}

osMutexId_t route_car_calibration_mutex(void)
{
    return (osMutexId_t)s_state.handles[ROUTE_CAR_RES_MUTEX_CALIBRATION];
}

osMutexId_t route_car_adc_mutex(void)
{
    return (osMutexId_t)s_state.handles[ROUTE_CAR_RES_MUTEX_ADC];
}

const route_car_heap_snapshot_t *route_car_resources_heap_snapshot(void)
{
    return &s_state.heap;
}

uint32_t route_car_static_ram_budget(uint32_t extra_bytes)
{
    if (extra_bytes > (UINT32_MAX - ROUTE_CAR_FIXED_BUFFER_BYTES)) {
        return UINT32_MAX;
    }
    return ROUTE_CAR_FIXED_BUFFER_BYTES + extra_bytes;
}

bool route_car_budget_check(uint32_t extra_bytes)
{
    if (extra_bytes > ROUTE_CAR_RAM_LIMIT_BYTES) {
        return false;
    }
    return extra_bytes <=
           (ROUTE_CAR_RAM_LIMIT_BYTES - ROUTE_CAR_FIXED_BUFFER_BYTES);
}
