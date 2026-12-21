#ifndef SAMPLING_STUB_AT32F403A_407_TMR_H
#define SAMPLING_STUB_AT32F403A_407_TMR_H

#include "at32f403a_407.h"

typedef struct {
    uint32_t tag;
} tmr_type;

#define TMR3 ((tmr_type *)0x40000400UL)

typedef enum {
    TMR_CLOCK_DIV1 = 0x00,
    TMR_CLOCK_DIV2 = 0x01,
    TMR_CLOCK_DIV4 = 0x02,
} tmr_clock_division_type;

typedef enum {
    TMR_COUNT_UP = 0x00,
    TMR_COUNT_DOWN = 0x01,
    TMR_COUNT_TWO_WAY_1 = 0x02,
    TMR_COUNT_TWO_WAY_2 = 0x04,
    TMR_COUNT_TWO_WAY_3 = 0x06,
} tmr_count_mode_type;

void tmr_reset(tmr_type *tmr_x);
void tmr_base_init(tmr_type *tmr_x, uint32_t tmr_pr, uint32_t tmr_div);
void tmr_cnt_dir_set(tmr_type *tmr_x, tmr_count_mode_type tmr_cnt_dir);
void tmr_clock_source_div_set(tmr_type *tmr_x,
                              tmr_clock_division_type tmr_clock_div);
void tmr_counter_value_set(tmr_type *tmr_x, uint32_t tmr_cnt_value);
uint32_t tmr_counter_value_get(tmr_type *tmr_x);
void tmr_counter_enable(tmr_type *tmr_x, confirm_state new_state);

#endif
