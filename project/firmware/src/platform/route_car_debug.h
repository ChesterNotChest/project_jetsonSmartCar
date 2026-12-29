/*
 * Bounded firmware diagnostics switch and boot/system snapshot.
 *
 * ROUTE_CAR_DEBUG is the explicit compile-time debug switch:
 *   - release default: 0 (no debug health output, DEBUG verb returns
 *     ERR|DEBUG|DEBUG_DISABLED);
 *   - diagnostic/test build: existing ROUTE_CAR_DIAGNOSTIC or
 *     ROUTE_CAR_TEST_HOOKS configuration maps to ROUTE_CAR_DEBUG=1 unless
 *     ROUTE_CAR_DEBUG is set explicitly on the command line.
 *
 * The boot failure line is always compiled (release and debug): it contains
 * stage, error, rc and the resource failure mask. Debug builds additionally
 * emit bounded module stage begin/end lines through the registered console
 * writer before the scheduler starts. Runtime health frames are emitted only
 * by the single serial TX thread as complete protocol frames.
 *
 * Protocol VERB NEVER changes STATUS fields/retry/watermark rules or STOP
 * priority:
 *   DEBUG|GET|UART      -> OK|DEBUG|GET|UART|irx=..|iovf=..|iovr=..|...
 *   DEBUG|GET|THREADS   -> OK|DEBUG|GET|THREADS|threads=..|queues=..|...
 *   DEBUG|GET|PROTOCOL  -> OK|DEBUG|GET|PROTOCOL|ms=..|tel=..|dbg=..|rxl=..|...
 *   DEBUG|GET|MEMORY    -> OK|DEBUG|GET|MEMORY|heap_valid=..|heap_total=..|...
 *   DEBUG|GET|BOOT      -> OK|DEBUG|GET|BOOT|build=..|debug_on=..|...
 *   DEBUG|ON / OFF      -> OK|DEBUG|ON|1 / OK|DEBUG|OFF|0
 *   release build       -> ERR|DEBUG|DEBUG_DISABLED
 *
 * Health frame payload (complete protocol frame, request 0):
 *   EVENT|DEBUG|HEALTH|ms=..|irx=..|ierr=..|rxl=..|txl=..|rxb=..|rxo=..|
 *     rxc=..|rxbf=..|txf=..|txd=..|txt=..|txdr=..
 *   ms=uptime ms, irx=USART RX IRQ accepted bytes, ierr=USART RX error count,
 *   rxl/txl=RX/TX poll loop iterations, rxb=protocol RX bytes,
 *   rxo=protocol valid commands, rxc=bad CRC frames,
 *   rxbf=bad frame/version/overflow frames, txf/txd=TX frames started/done,
 *   txt=TX timeouts, txdr=TX dropped bytes+control lines.
 */
#ifndef ROUTE_CAR_DEBUG_H
#define ROUTE_CAR_DEBUG_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ROUTE_CAR_DEBUG
#if (defined(ROUTE_CAR_DIAGNOSTIC) && (ROUTE_CAR_DIAGNOSTIC != 0)) || \
    (defined(ROUTE_CAR_TEST_HOOKS) && (ROUTE_CAR_TEST_HOOKS != 0))
#define ROUTE_CAR_DEBUG 1
#else
#define ROUTE_CAR_DEBUG 0
#endif
#endif

#define ROUTE_CAR_DEBUG_HEALTH_PERIOD_MS 1000U
#define ROUTE_CAR_DEBUG_BOOT_FAIL_MAX_BYTES 128U

typedef void (*route_car_debug_writer_t)(const char *data, uint32_t len);

typedef struct {
    uint32_t threads;
    uint32_t queues;
    uint32_t mutexes;
    uint32_t rx_ring_bytes;
    uint32_t tx_ring_bytes;
    bool resources_initialized;
    bool resources_started;
    bool resources_failed;
    uint32_t resources_failed_mask;
    bool heap_valid;
    uint32_t heap_total_bytes;
    uint32_t heap_used_bytes;
    uint32_t heap_free_bytes;
    uint32_t heap_max_free_node;
    uint32_t static_buffer_bytes;
    uint32_t ram_limit_bytes;
} route_car_debug_resources_t;

typedef struct {
    uint32_t reset_flags;
    char reset_reason[16];
    uint32_t threads;
    uint32_t queues;
    uint32_t mutexes;
    uint32_t rx_ring_bytes;
    uint32_t tx_ring_bytes;
    bool resources_initialized;
    bool resources_started;
    bool resources_failed;
    bool heap_valid;
    uint32_t resources_failed_mask;
    uint32_t heap_total_bytes;
    uint32_t heap_used_bytes;
    uint32_t heap_free_bytes;
    uint32_t heap_max_free_node;
    uint32_t static_buffer_bytes;
    uint32_t ram_limit_bytes;
    uint32_t debug_build;
    uint8_t boot_ok;
    uint8_t boot_failed;
    int32_t boot_rc;
    uint32_t boot_resource_mask;
    char boot_stage[16];
    char boot_error[24];
} route_car_debug_system_t;

/* Reset the debug/system snapshot and clear the boot writer. */
void route_car_debug_boot_init(void);

/* Register the pre-scheduler console line writer (route_car_main.c). */
void route_car_debug_set_writer(route_car_debug_writer_t writer);

/* Snapshot board reset flags/reason (called after board_init()). */
void route_car_debug_record_board(uint32_t reset_flags, uint32_t reset_reason);

/* Snapshot resource/heap/layout information (called by resources module). */
void route_car_debug_record_resources(const route_car_debug_resources_t *info);

/* Record successful startup; no extra line is emitted beyond the banner. */
void route_car_debug_boot_success(void);

/* Always-on startup failure line with stage/error/rc/resource mask. */
void route_car_debug_boot_fail(const char *stage, const char *error, int rc,
                               uint32_t resource_mask);

/* Debug-build only module stage begin/end console lines (complete lines). */
void route_car_debug_stage_begin(const char *stage);
void route_car_debug_stage_end(const char *stage, int rc);

/*
 * Copy the cached system snapshot. route_service.c marks this reference weak
 * so host links without the debug module still work; firmware links the
 * strong implementation from platform/route_car_debug.c.
 */
#ifdef ROUTE_CAR_DEBUG_WEAK_SYSTEM_GET
#define ROUTE_CAR_DEBUG_SYSTEM_ATTR __attribute__((weak))
#else
#define ROUTE_CAR_DEBUG_SYSTEM_ATTR
#endif
int route_car_debug_get_system(route_car_debug_system_t *out)
    ROUTE_CAR_DEBUG_SYSTEM_ATTR;
#undef ROUTE_CAR_DEBUG_SYSTEM_ATTR

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_DEBUG_H */
