#ifndef ROUTE_CAR_MOTION_TEST_STUBS_H
#define ROUTE_CAR_MOTION_TEST_STUBS_H

#include <stdbool.h>
#include <stdint.h>

#include "at32f403a_407.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_exint.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_misc.h"
#include "at32f403a_407_tmr.h"

void stub_motion_reset_all(void);

/* OS tick injection. */
void stub_os_set_tick_hz(uint32_t hz);
void stub_os_set_tick(uint32_t tick);
void stub_os_advance_ticks(uint32_t ticks);
uint32_t stub_os_tick(void);

/* Clock / GPIO / EXINT / TMR / NVIC inspection. */
uint32_t stub_clock_mask(void);
bool stub_gpio_configured(gpio_type *port, uint16_t pin);
gpio_mode_type stub_gpio_mode(gpio_type *port, uint16_t pin);
void stub_gpio_set_input(gpio_type *port, uint16_t pin, bool level);
bool stub_gpio_get_input(gpio_type *port, uint16_t pin);
uint32_t stub_gpio_remap_mask(void);
void stub_exint_set_flag(uint32_t lines);
void stub_exint_clear_flag(uint32_t lines);
uint32_t stub_exint_pending_flags(void);
void stub_tmr_corrupt_cctrl(tmr_type *tmr, uint32_t clear_mask);
void stub_tmr_corrupt_oen(tmr_type *tmr);
uint32_t stub_tmr_output_enable_calls(void);
uint32_t stub_tmr_channel_value(tmr_type *tmr,
                                tmr_channel_select_type channel);

#define STUB_TMR_WRITE_LOG_MAX 512U
typedef struct {
    uint8_t tmr;
    uint8_t channel;
    uint32_t value;
} stub_tmr_write_t;
void stub_tmr_clear_writes(void);
uint32_t stub_tmr_write_count(void);
const stub_tmr_write_t *stub_tmr_write_at(uint32_t index);
bool stub_nvic_enabled(IRQn_Type irqn);
uint32_t stub_nvic_priority(IRQn_Type irqn);

/* Critical-section counters. */
void stub_lock_reset_counters(void);
uint32_t stub_lock_sections(void);
uint32_t stub_lock_max_depth(void);
uint32_t stub_lock_depth(void);

#endif
