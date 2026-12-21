#ifndef SAMPLING_TEST_STUBS_H
#define SAMPLING_TEST_STUBS_H

#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>

#include "cmsis_os2.h"
#include "at32f403a_407_adc.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_tmr.h"

#define STUB_PC8_EVENT_MAX 64U
#define STUB_ADC_SEQ_MAX 32U

typedef struct {
    uint32_t time_us;
    bool level;
    uint32_t lock_depth;
    bool adc_mutex_locked;
} stub_pin_event_t;

/* Reset all virtual hardware, clocks, OS queues/locks and counters. */
void stub_reset(void);

/* Interrupt critical-section model. */
uint32_t stub_lock_depth(void);
uint32_t stub_lock_sections(void);
uint32_t stub_lock_max_depth(void);
void stub_lock_reset_counters(void);

/* Virtual time. */
uint32_t stub_tick(void);
void stub_set_tick(uint32_t tick);
void stub_set_tick_hz(uint32_t hz);
void stub_advance_ms(uint32_t ms);
uint32_t stub_virtual_us(void);

/* GPIO queries. */
bool stub_gpio_configured(gpio_type *port, uint16_t pin);
gpio_mode_type stub_gpio_mode(gpio_type *port, uint16_t pin);
gpio_pull_type stub_gpio_pull(gpio_type *port, uint16_t pin);
gpio_output_type stub_gpio_out_type(gpio_type *port, uint16_t pin);
bool stub_gpio_level(gpio_type *port, uint16_t pin);
uint32_t stub_pc8_event_count(void);
const stub_pin_event_t *stub_pc8_event_at(uint32_t index);
void stub_pc8_clear_events(void);

/* Clock / CRM queries. */
bool stub_clock_enabled(crm_periph_clock_type clock);
uint32_t stub_adc_div_get(void);
uint32_t stub_adc_div_set_calls(void);
uint32_t stub_clocks_freq_calls(void);
void stub_crm_set_clocks(uint32_t sclk_hz, uint32_t ahb_hz,
                         uint32_t apb2_hz, uint32_t apb1_hz);

/* TMR3 virtual 1 MHz timebase state. */
bool stub_tmr3_configured(void);
bool stub_tmr3_enabled(void);
uint32_t stub_tmr3_period(void);
uint32_t stub_tmr3_div(void);
uint32_t stub_tmr3_reset_calls(void);
uint32_t stub_tmr3_read_count(void);
uint32_t stub_tmr3_max_lock_depth(void);
uint32_t stub_tmr3_count_dir(void);
uint32_t stub_tmr3_clock_div(void);
void stub_tmr3_set_stalled(bool stalled);

/* ADC2 virtual state and stats. */
void stub_adc_set_raw(uint8_t channel, uint16_t raw);
void stub_adc_set_never_complete(uint8_t channel, bool never);
void stub_adc_set_complete_after(uint8_t channel, uint32_t polls);
void stub_adc_set_calibration_init_stuck(bool stuck);
void stub_adc_set_calibration_start_stuck(bool stuck);
uint32_t stub_adc_calibration_init_calls(void);
uint32_t stub_adc_calibration_start_calls(void);
uint32_t stub_adc_calibration_init_polls(void);
uint32_t stub_adc_calibration_start_polls(void);
uint32_t stub_adc_channel_select_count(void);
int32_t stub_adc_last_channel(void);
uint32_t stub_adc_last_sampletime(void);
uint32_t stub_adc_channel_select_seq(uint32_t index);
uint32_t stub_adc_channel_select_us(uint32_t index);
uint32_t stub_adc_trigger_count(void);
uint32_t stub_adc_trigger_seq_channel(uint32_t index);
uint32_t stub_adc_last_trigger_us(void);
uint32_t stub_adc_data_read_count(void);
int32_t stub_adc_last_data_channel(void);
uint32_t stub_adc_max_lock_depth(void);
uint32_t stub_adc_mutex_violations(void);
uint32_t stub_adc_base_config_calls(void);
uint32_t stub_adc_base_align(void);
uint32_t stub_adc_base_length(void);
uint32_t stub_adc_combine_mode(void);
bool stub_adc_enabled(void);
uint32_t stub_adc_trigger_select_calls(void);
bool stub_adc_trigger_select_enabled(void);
uint32_t stub_adc_trigger_select_source(void);

/* Mutex / queue observation. */
void stub_mutex_force_fail(bool force);
bool stub_adc_mutex_is_locked(void);
uint32_t stub_mutex_acquire_attempts(void);
uint32_t stub_mutex_timeouts(void);
uint32_t stub_mutex_acquires(void);
uint32_t stub_mutex_releases(void);
uint32_t stub_os_queue_item_count(osMessageQueueId_t mq_id);
uint32_t stub_os_queue_get_calls(void);
void stub_os_arm_queue_get_jump(jmp_buf *env, uint32_t after_calls);
uint32_t stub_os_alloc_calls(void);

#endif
