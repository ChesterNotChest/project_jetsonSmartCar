#ifndef AT32F403A_407_TMR_MOTION_STUB_H
#define AT32F403A_407_TMR_MOTION_STUB_H

#include "at32f403a_407.h"

typedef enum {
    TMR_SELECT_CHANNEL_1 = 0x00,
    TMR_SELECT_CHANNEL_1C = 0x01,
    TMR_SELECT_CHANNEL_2 = 0x02,
    TMR_SELECT_CHANNEL_2C = 0x03,
    TMR_SELECT_CHANNEL_3 = 0x04,
    TMR_SELECT_CHANNEL_3C = 0x05,
    TMR_SELECT_CHANNEL_4 = 0x06,
} tmr_channel_select_type;

typedef enum { TMR_COUNT_UP = 0 } tmr_count_direction_type;
typedef enum { TMR_OUTPUT_CONTROL_PWM_MODE_B = 0x70 } tmr_output_control_mode_type;
typedef enum { TMR_OUTPUT_ACTIVE_LOW = 0x02 } tmr_output_polarity_type;

typedef struct {
    tmr_output_control_mode_type oc_mode;
    confirm_state oc_idle_state;
    confirm_state occ_idle_state;
    tmr_output_polarity_type oc_polarity;
    tmr_output_polarity_type occ_polarity;
    confirm_state oc_output_state;
    confirm_state occ_output_state;
} tmr_output_config_type;

typedef struct {
    uint32_t pr;
    uint32_t div;
    struct {
        uint32_t tmren : 1;
        uint32_t ovfen : 1;
        uint32_t reserved : 30;
    } ctrl1_bit;
    uint32_t ctrl1;
    uint32_t cctrl;
    uint32_t ccr[7];
    union {
        uint32_t brk;
        struct {
            uint32_t dtc : 8;
            uint32_t wpc : 2;
            uint32_t fcsodis : 1;
            uint32_t fcsoen : 1;
            uint32_t brken : 1;
            uint32_t brkv : 1;
            uint32_t aoen : 1;
            uint32_t oen : 1;
            uint32_t reserved : 16;
        } brk_bit;
    };
} tmr_type;

extern tmr_type g_stub_tmr1;
extern tmr_type g_stub_tmr2;
extern tmr_type g_stub_tmr4;
extern tmr_type g_stub_tmr9;
#define TMR1 (&g_stub_tmr1)
#define TMR2 (&g_stub_tmr2)
#define TMR4 (&g_stub_tmr4)
#define TMR9 (&g_stub_tmr9)

void tmr_base_init(tmr_type *tmr_x, uint32_t tmr_pr, uint32_t tmr_div);
void tmr_cnt_dir_set(tmr_type *tmr_x, tmr_count_direction_type tmr_cnt_dir);
void tmr_output_default_para_init(tmr_output_config_type *tmr_output_struct);
void tmr_output_channel_config(tmr_type *tmr_x,
                               tmr_channel_select_type tmr_channel,
                               tmr_output_config_type *tmr_output_struct);
void tmr_channel_value_set(tmr_type *tmr_x,
                           tmr_channel_select_type tmr_channel,
                           uint32_t value);
void tmr_counter_enable(tmr_type *tmr_x, confirm_state new_state);
void tmr_output_enable(tmr_type *tmr_x, confirm_state new_state);

#endif
