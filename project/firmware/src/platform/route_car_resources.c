#include "route_car_resources.h"

#include <string.h>

#include "route_car_hooks.h"
#include "route_car_debug.h"
#include "los_memory.h"

extern unsigned int __heap_start;

/* Static thread stacks: LiteOS-M CMSIS osThreadNew honors attr.stack_mem. */
static uint8_t s_motion_stack[ROUTE_CAR_THREAD_STACK_BYTES] __attribute__((aligned(8)));
static uint8_t s_serial_rx_stack[ROUTE_CAR_THREAD_STACK_BYTES] __attribute__((aligned(8)));
static uint8_t s_serial_tx_stack[ROUTE_CAR_THREAD_STACK_BYTES] __attribute__((aligned(8)));
static uint8_t s_sampling_stack[ROUTE_CAR_THREAD_STACK_BYTES] __attribute__((aligned(8)));

static const route_car_resource_desc_t s_resource_table[ROUTE_CAR_RES_COUNT] = {
    {ROUTE_CAR_RES_THREAD_MOTION, "motion", "02/04",
     ROUTE_CAR_RESTYPE_THREAD, ROUTE_CAR_THREAD_STACK_BYTES, 1U, 0U,
     (int32_t)osPriorityAboveNormal,
     "static stack_mem s_motion_stack", 1U},
    {ROUTE_CAR_RES_THREAD_SERIAL_RX_CMD, "serial_rx_cmd", "03",
     ROUTE_CAR_RESTYPE_THREAD, ROUTE_CAR_THREAD_STACK_BYTES, 1U, 0U,
     (int32_t)osPriorityNormal,
     "static stack_mem s_serial_rx_stack", 2U},
    {ROUTE_CAR_RES_THREAD_SERIAL_TX, "serial_tx", "03",
     ROUTE_CAR_RESTYPE_THREAD, ROUTE_CAR_THREAD_STACK_BYTES, 1U, 0U,
     (int32_t)osPriorityNormal,
     "static stack_mem s_serial_tx_stack", 3U},
    {ROUTE_CAR_RES_THREAD_SAMPLING, "sampling", "05",
     ROUTE_CAR_RESTYPE_THREAD, ROUTE_CAR_THREAD_STACK_BYTES, 1U, 0U,
     (int32_t)osPriorityNormal,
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
    {"TMR4 CH3/CH4", "PD14,PD15", "02", "", "", "motor",
     "M1/iCar id0 PWM (TMR4_MUX, PWM mode B, active low, CCTRL 0x3300)",
     "", "reserved_for_02"},
    {"TMR9 CH1/CH2", "PE5,PE6", "02", "", "", "motor",
     "M2/iCar id1 PWM (TMR9_MUX, CCTRL 0x0033)", "", "reserved_for_02"},
    {"TMR2 CH1/CH2", "PA0,PA1", "02", "", "", "motor",
     "M3/iCar id2 PWM (default TMR2 mapping, no TMR2_MUX_10, CCTRL 0x0033)",
     "", "reserved_for_02"},
    {"TMR1 CH1/CH2C", "PE9,PE10", "02", "", "", "motor",
     "M4/iCar id3 PWM (TMR1_MUX_11, CH1 main + CH2C complementary PE10, "
     "OEN, CCTRL 0x00C3)", "", "reserved_for_02"},
    {"EXINT15_10 encoder M1", "PB14,PB15", "02", "EXINT15_10",
     "EXINT15_10_IRQHandler", "encoder",
     "M1/iCar id0 encoder strong Flash vector, line 14 A/PB14 + B/PB15, "
     "shared lines 10-15, NVIC priority 1",
     "1", "static_strong_vector_hw_unverified"},
    {"EXINT9_5 encoder M2", "PB8,PB9", "02", "EXINT9_5",
     "EXINT9_5_IRQHandler", "encoder",
     "M2/iCar id1 encoder strong Flash vector, line 8 A/PB8 + B/PB9, "
     "shared lines 5-9, NVIC priority 1",
     "1", "static_strong_vector_hw_unverified"},
    {"EXINT2 encoder M3", "PA2,PA3", "02", "EXINT2", "EXINT2_IRQHandler",
     "encoder", "M3/iCar id2 encoder strong Flash vector, line 2, NVIC priority 1",
     "1", "static_strong_vector_hw_unverified"},
    {"EXINT0 encoder M4", "PB0,PB1", "02", "EXINT0", "EXINT0_IRQHandler",
     "encoder", "M4/iCar id3 encoder strong Flash vector, line 0, NVIC priority 1",
     "1", "static_strong_vector_hw_unverified"},
    {"USART1", "PA9,PA10", "01/03", "USART1", "USART1_IRQHandler",
     "uart1_port", "CH340 bidirectional command/result 115200 8N1",
     "2", "implemented_01"},
    {"ADC2_IN4 MQ-2", "PA4", "05", "", "", "sensor_adc",
     "MQ-2 gas ADC2 channel 4", "", "reserved_for_05"},
    {"ADC2_IN6 PM2.5", "PA6", "05", "", "", "sensor_adc",
     "PM2.5 ADC2 channel 6", "", "reserved_for_05"},
    {"PC8 PM2.5 LED", "PC8", "05", "", "", "sensor_adc",
     "PM2.5 LED pulse drive", "", "reserved_for_05"},
    {"PC1", "PC1", "01", "", "", "board_init", "status LED", "", "implemented_01"},
    {"TMR3", "", "05", "", "", "sensor_adc",
     "PM2.5 pulse timing, internal 1 MHz, no pin mux, priority below encoder",
     "", "reserved_for_05"},
    {"SysTick / LiteOS tick", "", "kernel", "SysTick", "OsTickHandler",
     "kernel", "1000 Hz LiteOS tick and monotonic time", "kernel", "kernel"},
};

static const route_car_static_buffer_desc_t s_static_buffer_table[] = {
    {ROUTE_CAR_STATIC_BUF_RX_RING, "rx_ring", "01/03",
     "serial/uart1_port.c:s_rx_ring", 1024U, NULL},
    {ROUTE_CAR_STATIC_BUF_TX_RING, "tx_ring", "01/03",
     "serial/uart1_port.c:s_tx_ring", 512U, NULL},
    {ROUTE_CAR_STATIC_BUF_UART_PORT_STATE, "uart_port_state", "01/03",
     "serial/uart1_port.c:s_rx_head;serial/uart1_port.c:s_rx_tail;"
     "serial/uart1_port.c:s_tx_head;serial/uart1_port.c:s_tx_tail;"
     "serial/uart1_port.c:s_tx_inflight;serial/uart1_port.c:s_tx_writer_busy;"
     "serial/uart1_port.c:s_stats;serial/uart1_port.c:s_initialized", 65U, NULL},
    {ROUTE_CAR_STATIC_BUF_MOTION_CONTROL_STATE, "motion_control_state", "02",
     "motion/motion_control.c:s_initialized;motion/motion_control.c:s_motor_ok;"
     "motion/motion_control.c:s_pose;motion/motion_control.c:s_wheel_state;"
     "motion/motion_control.c:s_wheel_rt;motion/motion_control.c:s_dt_stats;"
     "motion/motion_control.c:s_cmd_mode;motion/motion_control.c:s_cmd_speed_mm_s;"
     "motion/motion_control.c:s_cmd_heading_mdeg;"
     "motion/motion_control.c:s_cmd_turn_rate_mdeg_s;"
     "motion/motion_control.c:s_pending_valid;"
     "motion/motion_control.c:s_pending_request;"
     "motion/motion_control.c:s_stop_requested;"
     "motion/motion_control.c:s_test_active;motion/motion_control.c:s_test;"
     "motion/motion_control.c:s_dist_remainder;"
     "motion/motion_control.c:s_prev_counts_per_m;"
     "motion/motion_control.c:s_heading_remainder;"
     "motion/motion_control.c:s_prev_track;"
     "motion/motion_control.c:s_prev_turn_scale;"
     "motion/motion_control.c:s_fault_wheel_mask;"
     "motion/motion_control.c:s_last_tick;"
     "motion/motion_control.c:s_last_tick_hz;"
     "motion/motion_control.c:s_have_last_tick;"
     "motion/motion_control.c:s_tick_remainder", 536U, NULL},
    {ROUTE_CAR_STATIC_BUF_MOTION_CALIBRATION_STATE, "motion_calibration_state",
     "02",
     "motion/calibration.c:s_state;motion/calibration.c:s_sections_set;"
     "motion/calibration.c:s_backend", 128U, NULL},
    {ROUTE_CAR_STATIC_BUF_MOTION_CALIBRATION_DIAG_STATE,
     "motion_calibration_diag_state", "02",
     "motion/calibration_diag.c:s_dispatcher", 4U, NULL},
    {ROUTE_CAR_STATIC_BUF_MOTION_AUX_STATE, "motion_aux_state", "02",
     "motion/encoder.c:s_encoder_counts;motion/motor_driver.c:s_motor_ready",
     17U, NULL},
    {ROUTE_CAR_STATIC_BUF_MISSION_SHARED_STATE, "mission_shared_state", "04",
     "mission/polyline_mission.c:s_shared;"
     "mission/polyline_mission.c:s_initialized", 357U, NULL},
    {ROUTE_CAR_STATIC_BUF_MISSION_WORKER_STATE, "mission_worker_state", "04",
     "mission/polyline_mission.c:s_worker", 1880U, NULL},
    {ROUTE_CAR_STATIC_BUF_ROUTE_STAGING, "route_staging", "03/04",
     "mission/route_store.c:s_staging", 400U, NULL},
    {ROUTE_CAR_STATIC_BUF_ROUTE_ACTIVE, "route_active", "03/04",
     "mission/route_store.c:s_active", 400U, NULL},
    {ROUTE_CAR_STATIC_BUF_ROUTE_STORE_STATE, "route_store_state", "03/04",
     "mission/route_store.c:s_staging_bits;"
     "mission/route_store.c:s_has_staging;mission/route_store.c:s_has_active;"
     "mission/route_store.c:s_high_water;"
     "mission/route_store.c:s_staging_last_ms", 20U,
     "mission/route_store.c:s_staging_id"},
    {ROUTE_CAR_STATIC_BUF_MISSION_HAL_STATE, "mission_hal_state", "04",
     "mission/mission_hal.c:s_cmd_outstanding;"
     "mission/mission_hal.c:s_cmd_tracking_ready", 5U, NULL},
    {ROUTE_CAR_STATIC_BUF_RESULT_SUMMARY_STATE, "result_summary_state", "04",
     "mission/result_store.c:s_summary;mission/result_store.c:s_trace_count;"
     "mission/result_store.c:s_sample_count;mission/result_store.c:s_version;"
     "mission/result_store.c:s_replaced_run_id", 64U, NULL},
    {ROUTE_CAR_STATIC_BUF_RESULT_TRACE, "result_trace", "04",
     "mission/result_store.c:s_trace", 4096U, NULL},
    {ROUTE_CAR_STATIC_BUF_RESULT_SAMPLES, "result_samples", "04/05",
     "mission/result_store.c:s_samples", 4608U, NULL},
    {ROUTE_CAR_STATIC_BUF_PROTOCOL_CACHE, "protocol_cache", "03",
     "serial/route_service.c:s_cache", 4448U, NULL},
    {ROUTE_CAR_STATIC_BUF_PROTOCOL_WORK_STATE, "protocol_work_state", "03",
     "serial/route_service.c:s_parser;serial/route_service.c:s_tx;"
     "serial/route_service.c:s_cache_next;"
     "serial/route_service.c:s_pending_stops;"
     "serial/route_service.c:s_pending_persist;"
     "serial/route_service.c:s_deferred;serial/route_service.c:s_deferred_len;"
     "serial/route_service.c:s_deferred_count;"
     "serial/route_service.c:s_priority_line;"
     "serial/route_service.c:s_priority_len;"
     "serial/route_service.c:s_priority_state;"
     "serial/route_service.c:s_input_body;serial/route_service.c:s_fields;"
     "serial/route_service.c:s_payload;serial/route_service.c:s_frame;"
     "serial/route_service.c:s_session;serial/route_service.c:s_high_water;"
     "serial/route_service.c:s_telemetry_enabled;"
     "serial/route_service.c:s_have_telemetry_time;"
     "serial/route_service.c:s_last_telemetry_ms;serial/route_service.c:s_stats;"
     "serial/route_service.c:s_last_result_run_id;"
     "serial/route_service.c:s_last_result_version;"
     "serial/route_service.c:s_result_replace_pending;"
     "serial/route_service.c:s_result_replace_run_id;"
     "serial/route_service.c:s_tx_payload;serial/route_service.c:s_tx_frame",
     5213U, NULL},
    {ROUTE_CAR_STATIC_BUF_PROTOCOL_PORT_TX_MESSAGES,
     "protocol_port_tx_messages", "03",
     "serial/protocol_port.c:s_tx_control_msg;"
     "serial/protocol_port.c:s_tx_telemetry_msg", 512U, NULL},
    {ROUTE_CAR_STATIC_BUF_SAMPLING_STATE, "sampling_state", "05",
     "sampling/sampling_service.c:s_initialized;"
     "sampling/sampling_service.c:s_busy;"
     "sampling/sampling_service.c:s_cancel_valid;"
     "sampling/sampling_service.c:s_cancel_run_id;"
     "sampling/sampling_service.c:s_cancel_job_seq;"
     "sampling/sampling_service.c:s_diag;"
     "sampling/sensor_adc.c:s_ready;sampling/sensor_adc.c:s_timer_ready;"
     "sampling/sensor_adc.c:s_locked;"
     "sampling/sensor_adc.c:s_session_budget_ms;"
     "sampling/sensor_adc.c:s_session_start_tick;"
     "sampling/sensor_adc.c:s_session_hz;sampling/sensor_adc.c:s_cpu_hz;"
     "sampling/sensor_adc.c:s_stats;sampling/sensor_pm25.c:s_initialized",
     189U, "sampling/sensor_adc.c:s_locked_channel"},
    {ROUTE_CAR_STATIC_BUF_PLATFORM_STATE, "platform_state", "01/02",
     "platform/board_init.c:s_led_mode;platform/board_init.c:s_led_on;"
     "platform/board_init.c:s_led_ticks;platform/board_init.c:s_reset_flags;"
     "platform/flash_store.c:s_io;"
     "platform/calibration_persist.c:s_generation;"
     "app/route_car_main.c:s_entry_called;app/route_car_main.c:s_startup_ok",
     30U, NULL},
    {ROUTE_CAR_STATIC_BUF_PLATFORM_RESOURCES_STATE,
     "platform_resources_state", "01",
     "platform/route_car_resources.c:s_state", 88U, NULL},
    {ROUTE_CAR_STATIC_BUF_PROTOCOL_DEBUG_STATE, "protocol_debug_state", "03",
     "serial/route_service.c:s_protocol_debug", 48U, NULL},
    {ROUTE_CAR_STATIC_BUF_PLATFORM_DEBUG_STATE, "platform_debug_state", "01",
     "platform/route_car_debug.c:s_debug_state", 160U, NULL},
};

typedef struct {
    void *handles[ROUTE_CAR_RES_COUNT];
    volatile uint32_t failed_mask;
    volatile bool initialized;
    volatile bool failed;
    volatile bool gate_open;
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

static void publish_debug_resources(void)
{
    route_car_debug_resources_t info;

    memset(&info, 0, sizeof(info));
    info.threads = ROUTE_CAR_THREAD_COUNT;
    info.queues = ROUTE_CAR_QUEUE_COUNT;
    info.mutexes = ROUTE_CAR_MUTEX_COUNT;
    info.rx_ring_bytes = ROUTE_CAR_RX_RING_BYTES;
    info.tx_ring_bytes = UART1_PORT_TX_RING_BYTES;
    info.static_buffer_bytes = ROUTE_CAR_STATIC_BUFFER_BYTES;
    info.ram_limit_bytes = ROUTE_CAR_RAM_LIMIT_BYTES;
    info.resources_initialized = s_state.initialized;
    info.resources_started = s_state.gate_open;
    info.resources_failed = s_state.failed;
    info.resources_failed_mask = s_state.failed_mask;
    info.heap_valid = s_state.heap.valid;
    info.heap_total_bytes = s_state.heap.total_bytes;
    info.heap_used_bytes = s_state.heap.used_after;
    info.heap_free_bytes = s_state.heap.free_after;
    info.heap_max_free_node = s_state.heap.max_free_node_after;
    route_car_debug_record_resources(&info);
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
    uint32_t now;

    for (;;) {
        if (s_state.failed) {
            board_park_motors();
            board_led_tick();
        } else {
            route_car_motion_step();
            board_led_tick();
        }
        now = osKernelGetTickCount();
        /* If a cycle overran its deadline, resync to now+period instead of
         * accumulating missed deadlines and bursting back-to-back steps. */
        if ((int32_t)(now - next) >= 0) {
            next = now + period;
        }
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
    if (s_state.failed) {
        route_car_failed_thread_loop(id);
        return;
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
        if (s_state.failed) {
            board_park_motors();
            if (id == ROUTE_CAR_RES_THREAD_MOTION) {
                board_led_tick();
            }
        }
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
    publish_debug_resources();

    for (i = 0U; i < ROUTE_CAR_RES_COUNT; i++) {
        const route_car_resource_desc_t *desc = &s_resource_table[i];
        if (!create_resource(desc)) {
            s_state.failed = true;
            s_state.failed_mask = (1UL << (uint32_t)desc->id);
            s_state.gate_open = false;
            failed_safe_state();
            publish_debug_resources();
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
    publish_debug_resources();
    return 0;
}

void route_car_resources_start(void)
{
    if (!s_state.initialized || s_state.failed) {
        return;
    }
    s_state.gate_open = true;
    publish_debug_resources();
}

void route_car_resources_abort(void)
{
    s_state.failed = true;
    s_state.gate_open = false;
    failed_safe_state();
    publish_debug_resources();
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

const route_car_static_buffer_desc_t *route_car_static_buffer_table(
    size_t *count)
{
    if (count != NULL) {
        *count = sizeof(s_static_buffer_table) /
                 sizeof(s_static_buffer_table[0]);
    }
    return s_static_buffer_table;
}

uint32_t route_car_static_buffer_total_bytes(void)
{
    uint32_t total = 0U;
    size_t i;
    size_t count = sizeof(s_static_buffer_table) /
                   sizeof(s_static_buffer_table[0]);

    for (i = 0U; i < count; i++) {
        total += s_static_buffer_table[i].bytes;
    }
    return total;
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
