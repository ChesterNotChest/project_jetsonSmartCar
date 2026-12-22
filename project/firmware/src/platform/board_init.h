/*
 * route_car board initialization: clocks, safe motor GPIO park, PC1 status
 * LED heartbeat, reset reason snapshot and linker heap boundary check.
 */
#ifndef ROUTE_CAR_BOARD_INIT_H
#define ROUTE_CAR_BOARD_INIT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ROUTE_CAR_RAM_BASE_ADDR 0x20000000UL
#define ROUTE_CAR_RAM_TOP_ADDR  0x20018000UL
#define ROUTE_CAR_RAM_SIZE_BYTES (96UL * 1024UL)

#define BOARD_RESET_FLAG_POWER_ON  (1UL << 0)
#define BOARD_RESET_FLAG_PIN       (1UL << 1)
#define BOARD_RESET_FLAG_SOFTWARE  (1UL << 2)
#define BOARD_RESET_FLAG_WATCHDOG  (1UL << 3)
#define BOARD_RESET_FLAG_WWDT      (1UL << 4)
#define BOARD_RESET_FLAG_LOW_POWER (1UL << 5)

typedef enum {
    BOARD_LED_MODE_STANDBY = 0,
    BOARD_LED_MODE_RUNNING = 1,
    BOARD_LED_MODE_FAULT = 2,
} board_led_mode_t;

typedef enum {
    BOARD_RESET_UNKNOWN = 0,
    BOARD_RESET_POWER_ON,
    BOARD_RESET_PIN,
    BOARD_RESET_SOFTWARE,
    BOARD_RESET_WATCHDOG,
    BOARD_RESET_WINDOW_WATCHDOG,
    BOARD_RESET_LOW_POWER,
} board_reset_reason_t;

/* Early park: enable GPIO/IOMUX clocks and drive the eight motor inputs low
 * as push-pull outputs. Call before other motor configuration on startup. */
void board_early_park(void);

/* Full board init: early park, PC8 output high, PC1 output low, reset-flag snapshot and LED
 * standby mode. Idempotent and safe to call after board_early_park(). */
void board_init(void);

/* Drive all eight motor H-bridge inputs low (AM2857 coast/stop). */
void board_park_motors(void);

/* PC1 status LED control. High level lights the LED. */
void board_led_set_mode(board_led_mode_t mode);
void board_led_tick(void);
board_led_mode_t board_led_mode(void);
bool board_led_is_on(void);

/* Reset reason snapshot captured by board_init(). */
uint32_t board_reset_flags(void);
board_reset_reason_t board_reset_reason(void);

/* Linker heap/stack boundary check. Returns true when
 * heap_start < heap_end <= stack_limit < stack_end <= ram_top. */
bool board_heap_range_valid(uintptr_t heap_start, uintptr_t heap_end,
                            uintptr_t stack_limit, uintptr_t stack_end,
                            uintptr_t ram_top);
bool board_check_linker_heap(void);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_BOARD_INIT_H */
