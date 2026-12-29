#!/usr/bin/env python3
"""Static resource table schema, source export and uniqueness checks."""
from __future__ import annotations

import copy
import hashlib
import json
import re
from pathlib import Path
from typing import Any

SOURCE_JSON_CANDIDATES = (
    "platform/route_car_resources.json",
    "route_car_resources.json",
    "platform/resources.json",
    "resources.json",
)
SOURCE_HEADER_CANDIDATES = (
    "platform/route_car_resources.h",
    "route_car_resources.h",
)


STATIC_BUFFER_BASELINE: list[dict[str, Any]] = [
    {
        "name": "rx_ring",
        "owner": "01/03",
        "bytes": 1024,
        "capacity": 1024,
        "item_size": 1,
        "kind": "static byte ring",
        "static_storage": True,
        "storage": "serial/uart1_port.c s_rx_ring[1024]",
        "symbols": ["serial/uart1_port.c:s_rx_ring"],
        "layout": "USART1 RX ring 1024 B",
        "create_order": 14,
    },
    {
        "name": "tx_ring",
        "owner": "01/03",
        "bytes": 512,
        "capacity": 512,
        "item_size": 1,
        "kind": "static byte ring",
        "static_storage": True,
        "storage": "serial/uart1_port.c s_tx_ring[512]",
        "symbols": ["serial/uart1_port.c:s_tx_ring"],
        "layout": "USART1 TX ring 512 B",
    },
    {
        "name": "uart_port_state",
        "owner": "01/03",
        "bytes": 65,
        "kind": "static state",
        "static_storage": True,
        "storage": "serial/uart1_port.c ring cursors/stats/init flags",
        "symbols": [
            "serial/uart1_port.c:s_rx_head",
            "serial/uart1_port.c:s_rx_tail",
            "serial/uart1_port.c:s_tx_head",
            "serial/uart1_port.c:s_tx_tail",
            "serial/uart1_port.c:s_tx_inflight",
            "serial/uart1_port.c:s_tx_writer_busy",
            "serial/uart1_port.c:s_stats",
            "serial/uart1_port.c:s_initialized",
        ],
        "layout": "ring cursors/TX state/uart1_port_stats_t(40)+initialized = 65 B",
    },
    {
        "name": "motion_control_state",
        "owner": "02",
        "bytes": 536,
        "kind": "static state",
        "static_storage": True,
        "storage": "motion/motion_control.c pose/wheel/test state",
        "symbols": [
            "motion/motion_control.c:s_initialized",
            "motion/motion_control.c:s_motor_ok",
            "motion/motion_control.c:s_pose",
            "motion/motion_control.c:s_wheel_state",
            "motion/motion_control.c:s_wheel_rt",
            "motion/motion_control.c:s_dt_stats",
            "motion/motion_control.c:s_cmd_mode",
            "motion/motion_control.c:s_cmd_speed_mm_s",
            "motion/motion_control.c:s_cmd_heading_mdeg",
            "motion/motion_control.c:s_cmd_turn_rate_mdeg_s",
            "motion/motion_control.c:s_pending_valid",
            "motion/motion_control.c:s_pending_request",
            "motion/motion_control.c:s_stop_requested",
            "motion/motion_control.c:s_test_active",
            "motion/motion_control.c:s_test",
            "motion/motion_control.c:s_dist_remainder",
            "motion/motion_control.c:s_prev_counts_per_m",
            "motion/motion_control.c:s_heading_remainder",
            "motion/motion_control.c:s_prev_track",
            "motion/motion_control.c:s_prev_turn_scale",
            "motion/motion_control.c:s_fault_wheel_mask",
            "motion/motion_control.c:s_last_tick",
            "motion/motion_control.c:s_last_tick_hz",
            "motion/motion_control.c:s_have_last_tick",
            "motion/motion_control.c:s_tick_remainder",
        ],
        "layout": "motion_control.c .bss 536 B (pose 24 + wheel_state 112 + wheel_rt 128 + dt_stats 56 + test 88 + control/remainders and alignment padding)",
    },
    {
        "name": "motion_calibration_state",
        "owner": "02",
        "bytes": 128,
        "kind": "static state",
        "static_storage": True,
        "storage": "motion/calibration.c s_state/s_sections_set/s_backend",
        "symbols": [
            "motion/calibration.c:s_state",
            "motion/calibration.c:s_sections_set",
            "motion/calibration.c:s_backend",
        ],
        "layout": "calibration_state_t 116 B + sections_set 4 B + backend 8 B",
    },
    {
        "name": "motion_calibration_diag_state",
        "owner": "02",
        "bytes": 4,
        "kind": "static state",
        "static_storage": True,
        "storage": "motion/calibration_diag.c s_dispatcher",
        "symbols": ["motion/calibration_diag.c:s_dispatcher"],
        "layout": "local CALIBRATE diagnostic dispatcher pointer 4 B (motion local diag integration)",
    },
    {
        "name": "motion_aux_state",
        "owner": "02",
        "bytes": 17,
        "kind": "static state",
        "static_storage": True,
        "storage": "motion/encoder.c s_encoder_counts + motor_driver.c s_motor_ready",
        "symbols": [
            "motion/encoder.c:s_encoder_counts",
            "motion/motor_driver.c:s_motor_ready",
        ],
        "layout": "4*int32 encoder counts 16 B + motor ready flag 1 B",
    },
    {
        "name": "mission_shared_state",
        "owner": "04",
        "bytes": 357,
        "kind": "static state",
        "static_storage": True,
        "storage": "mission/polyline_mission.c s_shared + s_initialized",
        "symbols": [
            "mission/polyline_mission.c:s_shared",
            "mission/polyline_mission.c:s_initialized",
        ],
        "layout": "mission_shared_t shared control/status snapshot 356 B + init flag 1 B",
    },
    {
        "name": "mission_worker_state",
        "owner": "04",
        "bytes": 1880,
        "kind": "mission worker/segment table",
        "static_storage": True,
        "storage": "mission/polyline_mission.c s_worker",
        "symbols": ["mission/polyline_mission.c:s_worker"],
        "layout": "single top-level symbol s_worker = route_data_t route copy (400 B) + mission_segment_t segments[31] (31*44=1364 B) + 116 B worker control; nested arrays counted once here",
    },
    {
        "name": "route_staging",
        "owner": "03/04",
        "bytes": 400,
        "kind": "route data",
        "static_storage": True,
        "storage": "mission/route_store.c s_staging",
        "symbols": ["mission/route_store.c:s_staging"],
        "layout": "route_data_t staging: 16 B header + 32 * 12 B route_point_t = 400 B; nested points counted once",
    },
    {
        "name": "route_active",
        "owner": "03/04",
        "bytes": 400,
        "kind": "route data",
        "static_storage": True,
        "storage": "mission/route_store.c s_active",
        "symbols": ["mission/route_store.c:s_active"],
        "layout": "route_data_t active: 16 B header + 32 * 12 B route_point_t = 400 B; nested points counted once",
    },
    {
        "name": "route_store_state",
        "owner": "03/04",
        "bytes": 20,
        "kind": "static state",
        "static_storage": True,
        "storage": "mission/route_store.c staging bitmap/flags/ids",
        "symbols": [
            "mission/route_store.c:s_staging_bits",
            "mission/route_store.c:s_has_staging",
            "mission/route_store.c:s_has_active",
            "mission/route_store.c:s_high_water",
            "mission/route_store.c:s_staging_last_ms",
        ],
        "optional_symbols": ["mission/route_store.c:s_staging_id"],
        "layout": "required state symbols 14 B + optional write-only s_staging_id 4 B (+2 B alignment) = 20 B budget; release -Os may eliminate s_staging_id while budget is unchanged",
    },
    {
        "name": "mission_hal_state",
        "owner": "04",
        "bytes": 5,
        "kind": "static state",
        "static_storage": True,
        "storage": "mission/mission_hal.c command outstanding tracking",
        "symbols": [
            "mission/mission_hal.c:s_cmd_outstanding",
            "mission/mission_hal.c:s_cmd_tracking_ready",
        ],
        "layout": "uint32 outstanding 4 B + ready flag 1 B",
    },
    {
        "name": "result_summary_state",
        "owner": "04",
        "bytes": 64,
        "kind": "result control",
        "static_storage": True,
        "storage": "mission/result_store.c summary/counters",
        "symbols": [
            "mission/result_store.c:s_summary",
            "mission/result_store.c:s_trace_count",
            "mission/result_store.c:s_sample_count",
            "mission/result_store.c:s_version",
            "mission/result_store.c:s_replaced_run_id",
        ],
        "layout": "result_summary_t 48 B + trace/sample/version/replaced counters 16 B = 64 B",
    },
    {
        "name": "result_trace",
        "owner": "04",
        "bytes": 4096,
        "capacity": 256,
        "item_size": 16,
        "kind": "result trace table",
        "static_storage": True,
        "storage": "mission/result_store.c s_trace[256]",
        "symbols": ["mission/result_store.c:s_trace"],
        "layout": "trace_record_t[256] = 256 * 16 B = 4096 B",
    },
    {
        "name": "result_samples",
        "owner": "04/05",
        "bytes": 4608,
        "capacity": 128,
        "item_size": 36,
        "kind": "sample record table",
        "static_storage": True,
        "storage": "mission/result_store.c s_samples[128]",
        "symbols": ["mission/result_store.c:s_samples"],
        "layout": "sample_record_t[128] = 128 * 36 B = 4608 B",
    },
    {
        "name": "protocol_cache",
        "owner": "03",
        "bytes": 4448,
        "capacity": 8,
        "item_size": 556,
        "kind": "protocol request/response cache",
        "static_storage": True,
        "storage": "serial/route_service.c s_cache[8]",
        "symbols": ["serial/route_service.c:s_cache"],
        "layout": "route_cache_entry_t[8] = 8 * 556 B = 4448 B",
    },
    {
        "name": "protocol_work_state",
        "owner": "03",
        "bytes": 5213,
        "kind": "static protocol buffers/state",
        "static_storage": True,
        "storage": "serial/route_service.c parser/tx/deferred/pending/rx/tx/page buffers and state",
        "symbols": [
            "serial/route_service.c:s_parser",
            "serial/route_service.c:s_tx",
            "serial/route_service.c:s_cache_next",
            "serial/route_service.c:s_pending_stops",
            "serial/route_service.c:s_pending_persist",
            "serial/route_service.c:s_deferred",
            "serial/route_service.c:s_deferred_len",
            "serial/route_service.c:s_deferred_count",
            "serial/route_service.c:s_priority_line",
            "serial/route_service.c:s_priority_len",
            "serial/route_service.c:s_priority_state",
            "serial/route_service.c:s_input_body",
            "serial/route_service.c:s_fields",
            "serial/route_service.c:s_payload",
            "serial/route_service.c:s_frame",
            "serial/route_service.c:s_session",
            "serial/route_service.c:s_high_water",
            "serial/route_service.c:s_telemetry_enabled",
            "serial/route_service.c:s_have_telemetry_time",
            "serial/route_service.c:s_last_telemetry_ms",
            "serial/route_service.c:s_stats",
            "serial/route_service.c:s_last_result_run_id",
            "serial/route_service.c:s_last_result_version",
            "serial/route_service.c:s_result_replace_pending",
            "serial/route_service.c:s_result_replace_run_id",
            "serial/route_service.c:s_tx_payload",
            "serial/route_service.c:s_tx_frame",
        ],
        "compiler_local_bytes": 416,
        "compiler_local_patterns": [
            "serial/route_service.c:trace_page.*",
            "serial/route_service.c:sample_page.*",
        ],
        "layout": "route_service.c .data/.bss 9661 B minus s_cache 4448 B = 5213 B; includes STOP priority slot s_priority_line[257]+len4+state1 and 24 named protocol symbols above plus compiler-local trace_page[8]*16 + sample_page[8]*36 = 416 B counted in this module total once",
    },
    {
        "name": "protocol_port_tx_messages",
        "owner": "03",
        "bytes": 512,
        "kind": "static tx formatting buffers",
        "static_storage": True,
        "storage": "serial/protocol_port.c s_tx_control_msg + s_tx_telemetry_msg",
        "symbols": [
            "serial/protocol_port.c:s_tx_control_msg",
            "serial/protocol_port.c:s_tx_telemetry_msg",
        ],
        "layout": "2 * ROUTE_PORT_LINE_MAX(256) = 512 B",
    },
    {
        "name": "sampling_state",
        "owner": "05",
        "bytes": 189,
        "kind": "static state",
        "static_storage": True,
        "storage": "sampling service/adc/pm25 static state",
        "symbols": [
            "sampling/sampling_service.c:s_initialized",
            "sampling/sampling_service.c:s_busy",
            "sampling/sampling_service.c:s_cancel_valid",
            "sampling/sampling_service.c:s_cancel_run_id",
            "sampling/sampling_service.c:s_cancel_job_seq",
            "sampling/sampling_service.c:s_diag",
            "sampling/sensor_adc.c:s_ready",
            "sampling/sensor_adc.c:s_timer_ready",
            "sampling/sensor_adc.c:s_locked",
            "sampling/sensor_adc.c:s_session_budget_ms",
            "sampling/sensor_adc.c:s_session_start_tick",
            "sampling/sensor_adc.c:s_session_hz",
            "sampling/sensor_adc.c:s_cpu_hz",
            "sampling/sensor_adc.c:s_stats",
            "sampling/sensor_pm25.c:s_initialized",
        ],
        "optional_symbols": ["sampling/sensor_adc.c:s_locked_channel"],
        "layout": "sampling_service.c 128 B + sensor_adc.c 60 B + sensor_pm25.c 1 B = 189 B (diagnostics cache included once; test-hook-only s_locked_channel is optional under release -Os with unchanged budget)",
    },
    {
        "name": "platform_state",
        "owner": "01/02",
        "bytes": 30,
        "kind": "static state",
        "static_storage": True,
        "storage": "board/flash/calibration persist/app static flags",
        "symbols": [
            "platform/board_init.c:s_led_mode",
            "platform/board_init.c:s_led_on",
            "platform/board_init.c:s_led_ticks",
            "platform/board_init.c:s_reset_flags",
            "platform/flash_store.c:s_io",
            "platform/calibration_persist.c:s_generation",
            "app/route_car_main.c:s_entry_called",
            "app/route_car_main.c:s_startup_ok",
        ],
        "layout": "board_init 12 B + flash_store 12 B + calibration_persist 4 B + app flags 2 B = 30 B (symbols 28 B + 2 B alignment)",
    },
    {
        "name": "platform_resources_state",
        "owner": "01",
        "bytes": 88,
        "kind": "static state",
        "static_storage": True,
        "storage": "platform/route_car_resources.c s_state",
        "symbols": ["platform/route_car_resources.c:s_state"],
        "layout": "resource handles/failure mask/heap snapshot state 88 B; four thread stacks (8192 B) are counted in threads and not duplicated here",
    },    {
        "name": "protocol_debug_state",
        "owner": "03",
        "bytes": 48,
        "kind": "protocol diagnostics state",
        "static_storage": True,
        "storage": "serial/route_service.c:s_protocol_debug",
        "symbols": ["serial/route_service.c:s_protocol_debug"],
        "layout": "debug switch and periodic health counters",
    },
    {
        "name": "platform_debug_state",
        "owner": "01",
        "bytes": 160,
        "kind": "platform boot diagnostics state",
        "static_storage": True,
        "storage": "platform/route_car_debug.c:s_debug_state",
        "symbols": ["platform/route_car_debug.c:s_debug_state"],
        "layout": "debug writer and boot/resource snapshot",
    },
]


def baseline_resource_table() -> dict[str, Any]:
    return {
        "schema_version": 1,
        "product": "route_car",
        "threads": [
            {
                "name": "motion",
                "owner": "02/04",
                "stack_bytes": 4096,
                "priority": "above_normal",
                "period_ms": 10,
                "static_storage": True,
                "create_order": 1,
            },
            {
                "name": "serial_rx_cmd",
                "owner": "03",
                "stack_bytes": 4096,
                "priority": "normal",
                "static_storage": True,
                "create_order": 2,
            },
            {
                "name": "serial_tx",
                "owner": "03",
                "stack_bytes": 4096,
                "priority": "normal",
                "static_storage": True,
                "create_order": 3,
            },
            {
                "name": "sampling",
                "owner": "05",
                "stack_bytes": 4096,
                "priority": "normal",
                "static_storage": True,
                "create_order": 4,
            },
        ],
        "queues": [
            {
                "name": "tx_control_q",
                "owner": "03",
                "count": 8,
                "msg_size": 256,
                "static_storage": False,
                "create_order": 5,
            },
            {
                "name": "tx_telemetry_slot",
                "owner": "03",
                "count": 1,
                "msg_size": 256,
                "static_storage": False,
                "create_order": 6,
            },
            {
                "name": "serial_cmd_q",
                "owner": "03/04",
                "count": 16,
                "msg_size": 32,
                "static_storage": False,
                "create_order": 7,
            },
            {
                "name": "sample_job_q",
                "owner": "04/05",
                "count": 4,
                "msg_size": 48,
                "static_storage": False,
                "create_order": 8,
            },
            {
                "name": "sample_result_q",
                "owner": "04/05",
                "count": 4,
                "msg_size": 48,
                "static_storage": False,
                "create_order": 9,
            },
        ],
        "mutexes": [
            {
                "name": "state_mutex",
                "owner": "02/04",
                "static_storage": True,
                "create_order": 10,
            },
            {
                "name": "result_mutex",
                "owner": "04/05",
                "static_storage": True,
                "create_order": 11,
            },
            {
                "name": "calibration_mutex",
                "owner": "02",
                "static_storage": True,
                "create_order": 12,
            },
            {
                "name": "adc_mutex",
                "owner": "05",
                "static_storage": True,
                "create_order": 13,
            },
        ],
        "buffers": copy.deepcopy(STATIC_BUFFER_BASELINE),
        "peripherals": [
            {
                "resource": "TMR4 CH3/CH4",
                "pins": ["PD14", "PD15"],
                "owner": "02",
                "purpose": "M1/iCar id0 PWM (TMR4_MUX, PWM mode B, active low, CCTRL 0x3300)",
                "irq": None,
                "vector": None,
                "init_owner": "motor",
                "status": "reserved_for_02",
            },
            {
                "resource": "TMR9 CH1/CH2",
                "pins": ["PE5", "PE6"],
                "owner": "02",
                "purpose": "M2/iCar id1 PWM (TMR9_MUX, CCTRL 0x0033)",
                "irq": None,
                "vector": None,
                "init_owner": "motor",
                "status": "reserved_for_02",
            },
            {
                "resource": "TMR2 CH1/CH2",
                "pins": ["PA0", "PA1"],
                "owner": "02",
                "purpose": "M3/iCar id2 PWM (default TMR2 mapping, no TMR2_MUX_10, CCTRL 0x0033)",
                "irq": None,
                "vector": None,
                "init_owner": "motor",
                "status": "reserved_for_02",
            },
            {
                "resource": "TMR1 CH1/CH2C",
                "pins": ["PE9", "PE10"],
                "owner": "02",
                "purpose": "M4/iCar id3 PWM (TMR1_MUX_11, CH1 main + CH2C complementary PE10, OEN, CCTRL 0x00C3)",
                "irq": None,
                "vector": None,
                "init_owner": "motor",
                "status": "reserved_for_02",
            },
            {
                "resource": "EXINT15_10 encoder M1",
                "pins": ["PB14", "PB15"],
                "owner": "02",
                "purpose": "M1/iCar id0 encoder EXINT15_10 strong vector",
                "irq": "EXINT15_10",
                "vector": "EXINT15_10_IRQHandler",
                "init_owner": "encoder",
                "status": "reserved_for_02",
            },
            {
                "resource": "EXINT9_5 encoder M2",
                "pins": ["PB8", "PB9"],
                "owner": "02",
                "purpose": "M2/iCar id1 encoder EXINT9_5 strong vector",
                "irq": "EXINT9_5",
                "vector": "EXINT9_5_IRQHandler",
                "init_owner": "encoder",
                "status": "reserved_for_02",
            },
            {
                "resource": "EXINT2 encoder M3",
                "pins": ["PA2", "PA3"],
                "owner": "02",
                "purpose": "M3/iCar id2 encoder EXINT2 strong vector",
                "irq": "EXINT2",
                "vector": "EXINT2_IRQHandler",
                "init_owner": "encoder",
                "status": "reserved_for_02",
            },
            {
                "resource": "EXINT0 encoder M4",
                "pins": ["PB0", "PB1"],
                "owner": "02",
                "purpose": "M4/iCar id3 encoder EXINT0 strong vector",
                "irq": "EXINT0",
                "vector": "EXINT0_IRQHandler",
                "init_owner": "encoder",
                "status": "reserved_for_02",
            },
            {
                "resource": "USART1",
                "pins": ["PA9", "PA10"],
                "owner": "01/03",
                "purpose": "CH340 bidirectional command/result 115200 8N1",
                "irq": "USART1",
                "vector": "USART1_IRQHandler",
                "init_owner": "uart1_port",
                "status": "implemented_01",
            },
            {
                "resource": "ADC2_IN4 MQ-2",
                "pins": ["PA4"],
                "owner": "05",
                "purpose": "MQ-2 gas ADC2 channel 4",
                "irq": None,
                "vector": None,
                "init_owner": "sensor_adc",
                "status": "reserved_for_05",
            },
            {
                "resource": "ADC2_IN6 PM2.5",
                "pins": ["PA6"],
                "owner": "05",
                "purpose": "PM2.5 ADC2 channel 6",
                "irq": None,
                "vector": None,
                "init_owner": "sensor_adc",
                "status": "reserved_for_05",
            },
            {
                "resource": "PC8 PM2.5 LED",
                "pins": ["PC8"],
                "owner": "05",
                "purpose": "PM2.5 LED pulse drive",
                "irq": None,
                "vector": None,
                "init_owner": "sensor_adc",
                "status": "reserved_for_05",
            },
            {
                "resource": "PC1",
                "pins": ["PC1"],
                "owner": "01",
                "purpose": "status LED",
                "irq": None,
                "vector": None,
                "init_owner": "board_init",
                "status": "implemented_01",
            },
            {
                "resource": "TMR3",
                "pins": [],
                "owner": "05",
                "purpose": "PM2.5 pulse timing, internal 1 MHz, no pin mux",
                "irq": None,
                "vector": None,
                "init_owner": "sensor_adc",
                "status": "reserved_for_05",
            },
            {
                "resource": "SysTick / LiteOS tick",
                "pins": [],
                "owner": "kernel",
                "purpose": "1000 Hz LiteOS tick and monotonic time",
                "irq": "SysTick",
                "vector": "OsTickHandler",
                "init_owner": "kernel",
                "status": "kernel",
            },
        ],
        "reserved_unused": [
            "TMR5",
            "TMR6",
            "TMR7",
            "TMR8",
            "TMR10",
            "TMR11",
            "DMA",
            "USART2",
            "I2C3",
            "SPI2",
            "PC2 buzzer",
        ],
    }


REQUIRED_THREADS = ("motion", "serial_rx_cmd", "serial_tx", "sampling")
REQUIRED_QUEUES = (
    "tx_control_q",
    "tx_telemetry_slot",
    "serial_cmd_q",
    "sample_job_q",
    "sample_result_q",
)
REQUIRED_MUTEX_KEYWORDS = ("state", "result", "calibration", "adc")
REQUIRED_BUFFERS = (
    "rx_ring",
    "tx_ring",
    "uart_port_state",
    "motion_control_state",
    "motion_calibration_state",
    "motion_calibration_diag_state",
    "motion_aux_state",
    "mission_shared_state",
    "mission_worker_state",
    "route_staging",
    "route_active",
    "route_store_state",
    "mission_hal_state",
    "result_summary_state",
    "result_trace",
    "result_samples",
    "protocol_cache",
    "protocol_work_state",
    "protocol_port_tx_messages",
    "sampling_state",
    "platform_state",
    "platform_resources_state",
    "protocol_debug_state",
    "platform_debug_state",
)
REQUIRED_BUFFER_SYMBOLS = (
    "serial/uart1_port.c:s_rx_ring",
    "serial/uart1_port.c:s_tx_ring",
    "motion/motion_control.c:s_pose",
    "motion/calibration.c:s_state",
    "motion/calibration_diag.c:s_dispatcher",
    "mission/polyline_mission.c:s_shared",
    "mission/polyline_mission.c:s_worker",
    "mission/route_store.c:s_staging",
    "mission/route_store.c:s_active",
    "mission/result_store.c:s_summary",
    "mission/result_store.c:s_trace",
    "mission/result_store.c:s_samples",
    "serial/route_service.c:s_cache",
    "serial/route_service.c:s_priority_line",
    "serial/route_service.c:s_priority_state",
    "serial/protocol_port.c:s_tx_control_msg",
    "sampling/sampling_service.c:s_diag",
    "sampling/sensor_adc.c:s_stats",
    "platform/route_car_resources.c:s_state",
)
STATIC_BUFFER_SYMBOL_RE = re.compile(
    r"^[A-Za-z0-9_./-]+\.c:[A-Za-z_][A-Za-z0-9_.]*$"
)
REQUIRED_PINS = (
    "PA0",
    "PA1",
    "PD14",
    "PD15",
    "PE5",
    "PE6",
    "PE9",
    "PE10",
    "PA2",
    "PA3",
    "PB0",
    "PB1",
    "PB14",
    "PB15",
    "PB9",
    "PB8",
    "PA9",
    "PA10",
    "PA4",
    "PA6",
    "PC8",
    "PC1",
)
REQUIRED_VECTORS = (
    "EXINT0_IRQHandler",
    "EXINT2_IRQHandler",
    "EXINT9_5_IRQHandler",
    "EXINT15_10_IRQHandler",
    "USART1_IRQHandler",
    "OsTickHandler",
)

REQUIRED_PERIPHERAL_MATCHERS: tuple[tuple[str, callable], ...] = (
    ("TMR4 CH3/CH4", lambda s, pins: "tmr4" in s and "ch3" in s),
    ("TMR9 CH1/CH2", lambda s, pins: "tmr9" in s and "ch1" in s),
    ("TMR2 CH1/CH2", lambda s, pins: "tmr2" in s and "ch1" in s),
    (
        "TMR1 CH1/CH2C",
        lambda s, pins: "tmr1" in s and ("ch2c" in s or ("pe9" in pins and "pe10" in pins)),
    ),
    ("EXINT0", lambda s, pins: "exint0" in s),
    ("EXINT2", lambda s, pins: "exint2" in s),
    ("EXINT9_5", lambda s, pins: "exint9_5" in s or "exint9" in s),
    ("EXINT15_10", lambda s, pins: "exint15" in s),
    ("USART1", lambda s, pins: "usart1" in s),
    (
        "ADC2_IN4",
        lambda s, pins: "adc2_in4" in s or ("adc2" in s and ("pa4" in pins or "ch4" in s)),
    ),
    (
        "ADC2_IN6",
        lambda s, pins: "adc2_in6" in s or ("adc2" in s and ("pa6" in pins or "ch6" in s)),
    ),
    ("PC8", lambda s, pins: "pc8" in pins or "pc8" in s),
    ("PC1", lambda s, pins: "pc1" in pins or "pc1" in s),
    ("TMR3", lambda s, pins: "tmr3" in s),
    ("SysTick", lambda s, pins: "systick" in s or "ostick" in s or "tick" in s),
)


def _normalize_table(data: Any) -> dict[str, Any]:
    if not isinstance(data, dict):
        raise ValueError("resource table JSON must be an object")
    if "resource_table" in data and isinstance(data["resource_table"], dict):
        data = data["resource_table"]
    required = ["threads", "queues", "mutexes", "buffers", "peripherals"]
    missing = [key for key in required if not isinstance(data.get(key), list)]
    if missing:
        raise ValueError(f"resource table JSON missing list fields: {missing}")
    table = copy.deepcopy(data)
    table.setdefault("schema_version", 1)
    table.setdefault("product", "route_car")
    table.setdefault("reserved_unused", [])
    # Accept name as alias for peripheral resource.
    for item in table["peripherals"]:
        if "resource" not in item and "name" in item:
            item["resource"] = item["name"]
        item.setdefault("pins", [])
        item.setdefault("owner", "")
        item.setdefault("purpose", "")
        item.setdefault("irq", None)
        item.setdefault("vector", None)
        item.setdefault("status", "")
    return table


def _parse_header_macros(header: Path) -> dict[str, int]:
    macros: dict[str, int] = {}
    text = header.read_text(encoding="utf-8", errors="replace")
    for match in re.finditer(
        r"^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)\s+(0x[0-9A-Fa-f]+|\d+)[uUlL]*\b",
        text,
        re.M,
    ):
        try:
            macros[match.group(1)] = int(match.group(2), 0)
        except ValueError:
            continue
    return macros


def _merge_header_macros(table: dict[str, Any], macros: dict[str, int]) -> list[str]:
    applied: list[str] = []
    upper_to_value = {key.upper(): (key, value) for key, value in macros.items()}

    def find_macro(*tokens: str, exclude: tuple[str, ...] = ()) -> tuple[str, int] | None:
        for upper, (original, value) in upper_to_value.items():
            if all(token in upper for token in tokens) and not any(
                bad in upper for bad in exclude
            ):
                return original, value
        return None

    for thread in table.get("threads", []):
        name = str(thread.get("name", "")).upper()
        if not name:
            continue
        found = find_macro(name, "STACK")
        if found:
            thread["stack_bytes"] = found[1]
            applied.append(f"{found[0]}->threads[{thread.get('name')}].stack_bytes")

    for queue in table.get("queues", []):
        name = str(queue.get("name", "")).upper()
        if not name:
            continue
        # Drop common Q suffix for macro matching (TX_CONTROL_Q -> TX_CONTROL).
        stem = name[:-2] if name.endswith("_Q") else name
        found_size = find_macro(stem, "MSG", "SIZE")
        if found_size:
            queue["msg_size"] = found_size[1]
            applied.append(f"{found_size[0]}->queues[{queue.get('name')}].msg_size")
        for token in ("COUNT", "DEPTH", "CAPACITY", "LEN"):
            found_count = find_macro(stem, token, exclude=("MSG",))
            if found_count:
                queue["count"] = found_count[1]
                applied.append(f"{found_count[0]}->queues[{queue.get('name')}].count")
                break

    for buffer in table.get("buffers", []):
        name = str(buffer.get("name", "")).upper()
        if "RX_RING" in name or name == "RX_RING":
            found = find_macro("RX_RING", "BYTES")
            if not found:
                found = find_macro("RX_RING", "SIZE")
            if found:
                buffer["bytes"] = found[1]
                if buffer.get("item_size") == 1:
                    buffer["capacity"] = found[1]
                applied.append(f"{found[0]}->buffers[{buffer.get('name')}].bytes")

    return applied


def load_source_export(src_root: Path) -> tuple[dict[str, Any], dict[str, Any]]:
    """Load route_car resource table exported by firmware/src.

    Preferred: platform/route_car_resources.json.
    Fallback: platform/route_car_resources.h numeric macros merged onto the
    documented 01 baseline; the report marks export_complete=false so the
    parent can align the src export interface.
    """
    json_path = next(
        (src_root / rel for rel in SOURCE_JSON_CANDIDATES if (src_root / rel).is_file()),
        None,
    )
    if json_path is not None:
        data = json.loads(json_path.read_text(encoding="utf-8"))
        table = _normalize_table(data)
        source_export = {
            "format": "json",
            "path": str(json_path),
            "relative_path": json_path.relative_to(src_root).as_posix(),
            "sha256": hashlib.sha256(json_path.read_bytes()).hexdigest(),
            "export_complete": True,
        }
        table["source_export"] = source_export
        return table, source_export

    header_path = next(
        (src_root / rel for rel in SOURCE_HEADER_CANDIDATES if (src_root / rel).is_file()),
        None,
    )
    if header_path is not None:
        macros = _parse_header_macros(header_path)
        table = baseline_resource_table()
        applied = _merge_header_macros(table, macros)
        source_export = {
            "format": "header_macros",
            "path": str(header_path),
            "relative_path": header_path.relative_to(src_root).as_posix(),
            "sha256": hashlib.sha256(header_path.read_bytes()).hexdigest(),
            "export_complete": False,
            "macro_count": len(macros),
            "applied_macros": applied,
            "note": (
                "Header fallback uses the documented 01 resource baseline with "
                "numeric macro overrides; add platform/route_car_resources.json "
                "for the complete source-exported table."
            ),
        }
        table["source_export"] = source_export
        return table, source_export

    raise FileNotFoundError(
        "resource table export missing from firmware/src; expected one of "
        f"{list(SOURCE_JSON_CANDIDATES + SOURCE_HEADER_CANDIDATES)} under {src_root}"
    )


def validate_resource_table(table: dict[str, Any]) -> dict[str, Any]:
    checks: dict[str, Any] = {}
    details: dict[str, Any] = {}

    threads = table.get("threads", [])
    queues = table.get("queues", [])
    mutexes = table.get("mutexes", [])
    buffers = table.get("buffers", [])
    peripherals = table.get("peripherals", [])

    thread_names = [str(item.get("name", "")) for item in threads]
    queue_names = [str(item.get("name", "")) for item in queues]
    mutex_names = [str(item.get("name", "")) for item in mutexes]
    buffer_names = [str(item.get("name", "")) for item in buffers]

    checks["threads_present_unique"] = (
        len(thread_names) == len(set(thread_names))
        and all(name in thread_names for name in REQUIRED_THREADS)
    )
    checks["queues_present_unique"] = (
        len(queue_names) == len(set(queue_names))
        and all(name in queue_names for name in REQUIRED_QUEUES)
    )
    checks["mutexes_present_unique"] = (
        len(mutex_names) == len(set(mutex_names))
        and all(
            any(keyword in name.lower() for name in mutex_names)
            for keyword in REQUIRED_MUTEX_KEYWORDS
        )
    )
    checks["buffers_present_unique"] = (
        len(buffer_names) == len(set(buffer_names))
        and all(name in buffer_names for name in REQUIRED_BUFFERS)
    )
    missing_buffers = [name for name in REQUIRED_BUFFERS if name not in buffer_names]
    details["missing_buffers"] = missing_buffers

    symbol_map: dict[str, str] = {}
    optional_symbol_map: dict[str, str] = {}
    duplicate_symbols: dict[str, list[str]] = {}
    invalid_symbols: list[str] = []
    invalid_layouts: list[str] = []
    for buffer in buffers:
        name = str(buffer.get("name", ""))
        symbols = buffer.get("symbols")
        if not isinstance(symbols, list) or not symbols:
            invalid_symbols.append(f"buffer:{name}:symbols")
            continue
        optional_symbols = buffer.get("optional_symbols", [])
        if not isinstance(optional_symbols, list):
            invalid_symbols.append(f"buffer:{name}:optional_symbols")
            optional_symbols = []
        for token in list(symbols) + list(optional_symbols):
            token_s = str(token)
            if not STATIC_BUFFER_SYMBOL_RE.match(token_s):
                invalid_symbols.append(f"buffer:{name}:{token_s}")
                continue
            target = symbol_map if token in symbols else optional_symbol_map
            if token_s in symbol_map or token_s in optional_symbol_map:
                prior = symbol_map.get(token_s) or optional_symbol_map.get(token_s)
                duplicate_symbols.setdefault(token_s, [str(prior)]).append(name)
            else:
                target[token_s] = name
        capacity = buffer.get("capacity")
        item_size = buffer.get("item_size")
        if isinstance(capacity, int) and isinstance(item_size, int):
            if capacity <= 0 or item_size <= 0 or capacity * item_size != int(buffer.get("bytes", -1)):
                invalid_layouts.append(f"buffer:{name}:capacity*item_size")
        compiler_local = buffer.get("compiler_local_bytes")
        if compiler_local is not None:
            if (
                not isinstance(compiler_local, int)
                or compiler_local < 0
                or compiler_local > int(buffer.get("bytes", 0))
            ):
                invalid_layouts.append(f"buffer:{name}:compiler_local_bytes")
        local_patterns = buffer.get("compiler_local_patterns")
        if local_patterns is not None:
            if not isinstance(local_patterns, list) or any(
                not isinstance(pat, str) or not STATIC_BUFFER_SYMBOL_RE.match(pat.replace("*", "x"))
                for pat in local_patterns
            ):
                invalid_layouts.append(f"buffer:{name}:compiler_local_patterns")
    missing_buffer_symbols = [
        token for token in REQUIRED_BUFFER_SYMBOLS if token not in symbol_map
    ]
    checks["static_buffer_symbols_present"] = not invalid_symbols
    checks["static_buffer_symbols_unique"] = not duplicate_symbols
    checks["static_buffer_layout_consistent"] = not invalid_layouts
    checks["static_buffer_required_symbols_covered"] = not missing_buffer_symbols
    details["invalid_buffer_symbols"] = invalid_symbols
    details["duplicate_buffer_symbols"] = duplicate_symbols
    details["invalid_buffer_layouts"] = invalid_layouts
    details["missing_buffer_symbols"] = missing_buffer_symbols
    details["registered_required_buffer_symbols"] = len(symbol_map)
    details["registered_optional_buffer_symbols"] = len(optional_symbol_map)
    details["registered_buffer_symbols"] = len(symbol_map) + len(optional_symbol_map)

    invalid_sizes = []
    for thread in threads:
        if not isinstance(thread.get("stack_bytes"), int) or thread["stack_bytes"] <= 0:
            invalid_sizes.append(f"thread:{thread.get('name')}:stack_bytes")
    for queue in queues:
        if (
            not isinstance(queue.get("count"), int)
            or queue["count"] <= 0
            or not isinstance(queue.get("msg_size"), int)
            or queue["msg_size"] <= 0
        ):
            invalid_sizes.append(f"queue:{queue.get('name')}:count/msg_size")
    for buffer in buffers:
        if not isinstance(buffer.get("bytes"), int) or buffer["bytes"] <= 0:
            invalid_sizes.append(f"buffer:{buffer.get('name')}:bytes")
    checks["positive_capacities"] = not invalid_sizes
    details["invalid_sizes"] = invalid_sizes

    # Peripheral coverage and uniqueness of pins / irq / vector / resource id.
    pin_owners: dict[str, list[str]] = {}
    irq_owners: dict[str, list[str]] = {}
    vector_owners: dict[str, list[str]] = {}
    resource_names: list[str] = []
    for item in peripherals:
        resource = str(item.get("resource", "")).strip()
        resource_names.append(resource)
        for pin in item.get("pins", []) or []:
            pin_owners.setdefault(str(pin).upper(), []).append(resource)
        irq = item.get("irq")
        if irq:
            irq_owners.setdefault(str(irq), []).append(resource)
        vector = item.get("vector")
        if vector:
            vector_owners.setdefault(str(vector), []).append(resource)

    duplicate_resources = sorted({name for name in resource_names if resource_names.count(name) > 1})
    duplicate_pins = {pin: owners for pin, owners in pin_owners.items() if len(owners) > 1}
    duplicate_irqs = {irq: owners for irq, owners in irq_owners.items() if len(owners) > 1}
    duplicate_vectors = {
        vector: owners for vector, owners in vector_owners.items() if len(owners) > 1
    }
    checks["peripheral_resource_unique"] = not duplicate_resources and all(resource_names)
    checks["pins_unique"] = not duplicate_pins
    checks["irq_unique"] = not duplicate_irqs
    checks["vectors_unique"] = not duplicate_vectors
    details["duplicate_resources"] = duplicate_resources
    details["duplicate_pins"] = duplicate_pins
    details["duplicate_irqs"] = duplicate_irqs
    details["duplicate_vectors"] = duplicate_vectors

    missing_pins = [pin for pin in REQUIRED_PINS if pin.upper() not in pin_owners]
    missing_vectors = [vector for vector in REQUIRED_VECTORS if vector not in vector_owners]
    entries = []
    for item in peripherals:
        pins = " ".join(str(pin).upper() for pin in item.get("pins", []) or [])
        text = " ".join(
            str(item.get(key, "") or "")
            for key in ("resource", "purpose", "irq", "vector", "status")
        ).lower()
        entries.append((text, pins))
    missing_peripherals = []
    for label, matcher in REQUIRED_PERIPHERAL_MATCHERS:
        if not any(matcher(text, pins) for text, pins in entries):
            missing_peripherals.append(label)
    checks["required_pins_covered"] = not missing_pins
    checks["required_vectors_covered"] = not missing_vectors
    checks["required_peripherals_covered"] = not missing_peripherals
    details["missing_pins"] = missing_pins
    details["missing_vectors"] = missing_vectors
    details["missing_peripherals"] = missing_peripherals

    owner_map = {str(item.get("resource", "")): str(item.get("owner", "")) for item in peripherals}
    checks["all_peripherals_have_owner"] = all(owner_map.values())
    details["owners"] = owner_map

    details["coverage"] = {
        "threads": thread_names,
        "queues": queue_names,
        "mutexes": mutex_names,
        "buffers": buffer_names,
        "peripheral_count": len(peripherals),
        "pin_count": len(pin_owners),
        "vector_count": len(vector_owners),
    }

    budget = {
        "thread_stacks_bytes": sum(
            int(t.get("stack_bytes", 0)) for t in threads if isinstance(t.get("stack_bytes"), int)
        ),
        "queue_storage_bytes": sum(
            int(q.get("count", 0)) * int(q.get("msg_size", 0))
            for q in queues
            if isinstance(q.get("count"), int) and isinstance(q.get("msg_size"), int)
        ),
        "buffer_bytes": sum(
            int(b.get("bytes", 0)) for b in buffers if isinstance(b.get("bytes"), int)
        ),
        "buffer_count": len(buffers),
        "buffer_symbol_count": len(symbol_map) + len(optional_symbol_map),
        "buffer_required_symbol_count": len(symbol_map),
        "buffer_optional_symbol_count": len(optional_symbol_map),
        "mutex_count": len(mutexes),
    }
    budget["static_total_bytes"] = (
        budget["thread_stacks_bytes"]
        + budget["queue_storage_bytes"]
        + budget["buffer_bytes"]
    )
    details["static_budget_estimate"] = budget

    return {
        "checks": checks,
        "details": details,
        "pass": all(bool(value) for value in checks.values()),
    }


def verify_buffer_symbol_budgets(
    table: dict[str, Any], symbol_sizes: dict[str, int]
) -> dict[str, Any]:
    """Verify registered static buffer budgets against measured symbol sizes.

    symbol_sizes maps "source.c:symbol" tokens from buffer entries to actual
    ELF/object symbol sizes. Required symbols in ``symbols`` must be present;
    tokens in ``optional_symbols`` may be absent in release -Os builds when
    optimized away, and are counted only when present. The listed symbol bytes
    plus compiler_local_bytes must not exceed the unchanged bytes budget.
    """
    buffers = table.get("buffers", [])
    entries = []
    missing: list[str] = []
    missing_optional: list[str] = []
    errors: list[str] = []
    symbol_total = 0
    for buffer in buffers:
        name = str(buffer.get("name", ""))
        budget = int(buffer.get("bytes", 0))
        local_bytes = int(buffer.get("compiler_local_bytes", 0) or 0)
        listed_total = 0
        required_missing: list[str] = []
        optional_present: list[str] = []
        optional_absent: list[str] = []
        for token in buffer.get("symbols", []) or []:
            token_s = str(token)
            if token_s not in symbol_sizes:
                missing.append(token_s)
                required_missing.append(token_s)
                continue
            size = int(symbol_sizes[token_s])
            if size <= 0:
                errors.append(f"buffer:{name}:{token_s}:nonpositive_size")
                continue
            listed_total += size
        for token in buffer.get("optional_symbols", []) or []:
            token_s = str(token)
            if token_s not in symbol_sizes:
                missing_optional.append(token_s)
                optional_absent.append(token_s)
                continue
            size = int(symbol_sizes[token_s])
            if size <= 0:
                errors.append(f"buffer:{name}:{token_s}:nonpositive_size")
                continue
            listed_total += size
            optional_present.append(token_s)
        symbol_total += listed_total
        effective = listed_total + local_bytes
        if effective > budget:
            errors.append(
                f"buffer:{name}:symbol_bytes({effective})>budget({budget})"
            )
        entries.append(
            {
                "name": name,
                "bytes": budget,
                "listed_symbol_bytes": listed_total,
                "compiler_local_bytes": local_bytes,
                "slack_bytes": budget - effective,
                "required_symbols_missing": required_missing,
                "optional_symbols_present": optional_present,
                "optional_symbols_absent": optional_absent,
            }
        )
    return {
        "pass": not missing and not errors,
        "missing_symbols": missing,
        "missing_optional_symbols": missing_optional,
        "errors": errors,
        "entries": entries,
        "listed_symbol_bytes_total": symbol_total,
        "registered_buffer_bytes": sum(int(b.get("bytes", 0)) for b in buffers),
    }


def _main(argv: list[str] | None = None) -> int:
    import argparse

    parser = argparse.ArgumentParser(description="Validate route_car resource table")
    parser.add_argument(
        "--src",
        type=Path,
        default=Path(__file__).resolve().parents[1] / "src",
        help="firmware/src root containing platform/route_car_resources.json",
    )
    args = parser.parse_args(argv)
    table, source_export = load_source_export(args.src)
    validation = validate_resource_table(table)
    summary = {
        "pass": validation["pass"],
        "source_export": {
            "format": source_export.get("format"),
            "relative_path": source_export.get("relative_path"),
            "sha256": source_export.get("sha256"),
        },
        "failed_checks": [
            name for name, ok in validation["checks"].items() if not ok
        ],
        "static_budget_estimate": validation["details"].get(
            "static_budget_estimate", {}
        ),
        "details": {
            key: validation["details"].get(key)
            for key in (
                "missing_buffers",
                "invalid_buffer_symbols",
                "duplicate_buffer_symbols",
                "invalid_buffer_layouts",
                "missing_buffer_symbols",
                "registered_buffer_symbols",
                "registered_required_buffer_symbols",
                "registered_optional_buffer_symbols",
            )
        },
    }
    print(json.dumps(summary, ensure_ascii=False, indent=2))
    return 0 if validation["pass"] else 1


if __name__ == "__main__":
    raise SystemExit(_main())
