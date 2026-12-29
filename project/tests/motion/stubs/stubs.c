#include "motion_stubs.h"

#include <string.h>

#include "los_interrupt.h"

tmr_type g_stub_tmr1;
tmr_type g_stub_tmr2;
tmr_type g_stub_tmr4;
tmr_type g_stub_tmr9;
exint_type g_stub_exint;

typedef struct {
    bool configured[5][16];
    gpio_mode_type mode[5][16];
    gpio_pull_type pull[5][16];
    gpio_output_type out_type[5][16];
    bool level[5][16];
} stub_gpio_state_t;

static stub_gpio_state_t g_gpio;
static uint32_t g_clock_mask;
static uint32_t g_remap_mask;
static uint32_t g_exint_flags;
static uint32_t g_tmr_corrupt_mask[4];
static bool g_tmr_oen_corrupt[4];
static uint32_t g_tmr_output_enable_calls;
static bool g_nvic_enabled[64];
static uint32_t g_nvic_priority[64];
static uint32_t g_os_tick_hz = 1000U;
static uint32_t g_os_tick;
static uint32_t g_primask;
static uint32_t g_lock_depth;
static uint32_t g_lock_max_depth;
static uint32_t g_lock_sections;
static stub_tmr_write_t g_tmr_writes[STUB_TMR_WRITE_LOG_MAX];
static uint32_t g_tmr_write_count;

static int port_index(gpio_type *port)
{
    if (port == GPIOA) {
        return 0;
    }
    if (port == GPIOB) {
        return 1;
    }
    if (port == GPIOC) {
        return 2;
    }
    if (port == GPIOD) {
        return 3;
    }
    if (port == GPIOE) {
        return 4;
    }
    return -1;
}

static int port_pin_index(uint16_t pin)
{
    int i;
    for (i = 0; i < 16; i++) {
        if (pin == (uint16_t)(1U << i)) {
            return i;
        }
    }
    return -1;
}

static int tmr_index(tmr_type *tmr)
{
    if (tmr == TMR2) {
        return 0;
    }
    if (tmr == TMR4) {
        return 1;
    }
    if (tmr == TMR9) {
        return 2;
    }
    if (tmr == TMR1) {
        return 3;
    }
    return -1;
}

void stub_motion_reset_all(void)
{
    memset(&g_gpio, 0, sizeof(g_gpio));
    g_clock_mask = 0U;
    g_remap_mask = 0U;
    g_exint_flags = 0U;
    memset(&g_stub_tmr1, 0, sizeof(g_stub_tmr1));
    memset(&g_stub_tmr2, 0, sizeof(g_stub_tmr2));
    memset(&g_stub_tmr4, 0, sizeof(g_stub_tmr4));
    memset(&g_stub_tmr9, 0, sizeof(g_stub_tmr9));
    memset(&g_stub_exint, 0, sizeof(g_stub_exint));
    memset(g_tmr_corrupt_mask, 0, sizeof(g_tmr_corrupt_mask));
    memset(g_tmr_oen_corrupt, 0, sizeof(g_tmr_oen_corrupt));
    g_tmr_output_enable_calls = 0U;
    memset(g_nvic_enabled, 0, sizeof(g_nvic_enabled));
    memset(g_nvic_priority, 0, sizeof(g_nvic_priority));
    g_os_tick_hz = 1000U;
    g_os_tick = 0U;
    g_primask = 0U;
    g_lock_depth = 0U;
    g_lock_max_depth = 0U;
    g_lock_sections = 0U;
    g_tmr_write_count = 0U;
}

void stub_os_set_tick_hz(uint32_t hz)
{
    g_os_tick_hz = hz;
}

void stub_os_set_tick(uint32_t tick)
{
    g_os_tick = tick;
}

void stub_os_advance_ticks(uint32_t ticks)
{
    g_os_tick += ticks;
}

uint32_t stub_os_tick(void)
{
    return g_os_tick;
}

uint32_t osKernelGetTickCount(void)
{
    return g_os_tick;
}

uint32_t osKernelGetTickFreq(void)
{
    return g_os_tick_hz;
}

void crm_periph_clock_enable(crm_periph_clock_type value, confirm_state new_state)
{
    if (new_state == TRUE) {
        g_clock_mask |= value;
    } else {
        g_clock_mask &= ~value;
    }
}

uint32_t stub_clock_mask(void)
{
    return g_clock_mask;
}

void gpio_default_para_init(gpio_init_type *gpio_init_struct)
{
    if (gpio_init_struct == NULL) {
        return;
    }
    memset(gpio_init_struct, 0, sizeof(*gpio_init_struct));
    gpio_init_struct->gpio_pull = GPIO_PULL_NONE;
    gpio_init_struct->gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio_init_struct->gpio_mode = GPIO_MODE_INPUT;
    gpio_init_struct->gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
}

void gpio_init(gpio_type *gpio_x, gpio_init_type *gpio_init_struct)
{
    int port = port_index(gpio_x);
    int pin;
    if (port < 0 || gpio_init_struct == NULL) {
        return;
    }
    for (pin = 0; pin < 16; pin++) {
        if ((gpio_init_struct->gpio_pins & (1U << pin)) != 0U) {
            g_gpio.configured[port][pin] = true;
            g_gpio.mode[port][pin] = gpio_init_struct->gpio_mode;
            g_gpio.pull[port][pin] = gpio_init_struct->gpio_pull;
            g_gpio.out_type[port][pin] = gpio_init_struct->gpio_out_type;
        }
    }
}

void gpio_bits_set(gpio_type *gpio_x, uint16_t pins)
{
    int port = port_index(gpio_x);
    int pin;
    if (port < 0) {
        return;
    }
    for (pin = 0; pin < 16; pin++) {
        if ((pins & (1U << pin)) != 0U) {
            g_gpio.level[port][pin] = true;
        }
    }
}

void gpio_bits_reset(gpio_type *gpio_x, uint16_t pins)
{
    int port = port_index(gpio_x);
    int pin;
    if (port < 0) {
        return;
    }
    for (pin = 0; pin < 16; pin++) {
        if ((pins & (1U << pin)) != 0U) {
            g_gpio.level[port][pin] = false;
        }
    }
}

flag_status gpio_input_data_bit_read(gpio_type *gpio_x, uint16_t pins)
{
    int port = port_index(gpio_x);
    int pin = port_pin_index(pins);
    if (port < 0 || pin < 0) {
        return RESET;
    }
    return g_gpio.level[port][pin] ? SET : RESET;
}

void gpio_pin_remap_config(uint32_t gpio_remap, confirm_state new_state)
{
    if (new_state == TRUE) {
        g_remap_mask |= gpio_remap;
    } else {
        g_remap_mask &= ~gpio_remap;
    }
}

void gpio_exint_line_config(gpio_port_source_type gpio_port_source,
                            gpio_pins_source_type gpio_pin_source)
{
    (void)gpio_port_source;
    (void)gpio_pin_source;
}

bool stub_gpio_configured(gpio_type *port, uint16_t pin)
{
    int p = port_index(port);
    int n = port_pin_index(pin);
    return (p >= 0 && n >= 0) ? g_gpio.configured[p][n] : false;
}

gpio_mode_type stub_gpio_mode(gpio_type *port, uint16_t pin)
{
    int p = port_index(port);
    int n = port_pin_index(pin);
    return (p >= 0 && n >= 0) ? g_gpio.mode[p][n] : GPIO_MODE_INPUT;
}

void stub_gpio_set_input(gpio_type *port, uint16_t pin, bool level)
{
    int p = port_index(port);
    int n = port_pin_index(pin);
    if (p >= 0 && n >= 0) {
        g_gpio.level[p][n] = level;
    }
}

bool stub_gpio_get_input(gpio_type *port, uint16_t pin)
{
    int p = port_index(port);
    int n = port_pin_index(pin);
    return (p >= 0 && n >= 0) ? g_gpio.level[p][n] : false;
}

uint32_t stub_gpio_remap_mask(void)
{
    return g_remap_mask;
}

void exint_default_para_init(exint_init_type *exint_struct)
{
    if (exint_struct != NULL) {
        memset(exint_struct, 0, sizeof(*exint_struct));
    }
}

void exint_init(exint_init_type *exint_struct)
{
    if (exint_struct == NULL) {
        return;
    }
    if (exint_struct->line_enable == TRUE) {
        g_stub_exint.inten |= exint_struct->line_select;
    } else {
        g_stub_exint.inten &= ~exint_struct->line_select;
    }
    if (exint_struct->line_polarity == EXINT_TRIGGER_BOTH_EDGE) {
        g_stub_exint.polcfg1 |= exint_struct->line_select;
        g_stub_exint.polcfg2 |= exint_struct->line_select;
    } else if (exint_struct->line_polarity == EXINT_TRIGGER_RISING_EDGE) {
        g_stub_exint.polcfg1 |= exint_struct->line_select;
        g_stub_exint.polcfg2 &= ~exint_struct->line_select;
    } else {
        g_stub_exint.polcfg1 &= ~exint_struct->line_select;
        g_stub_exint.polcfg2 |= exint_struct->line_select;
    }
}

void exint_flag_clear(uint32_t exint_line)
{
    g_exint_flags &= ~exint_line;
}

flag_status exint_flag_get(uint32_t exint_line)
{
    return (g_exint_flags & exint_line) != 0U ? SET : RESET;
}

void stub_exint_set_flag(uint32_t lines)
{
    g_exint_flags |= lines;
}

void stub_exint_clear_flag(uint32_t lines)
{
    g_exint_flags &= ~lines;
}

uint32_t stub_exint_pending_flags(void)
{
    return g_exint_flags;
}

void tmr_base_init(tmr_type *tmr_x, uint32_t tmr_pr, uint32_t tmr_div)
{
    int idx = tmr_index(tmr_x);
    if (idx < 0) {
        return;
    }
    tmr_x->pr = tmr_pr;
    tmr_x->div = tmr_div;
    tmr_x->cctrl = 0U;
    memset(tmr_x->ccr, 0, sizeof(tmr_x->ccr));
    tmr_x->ctrl1_bit.tmren = 0U;
}

void tmr_cnt_dir_set(tmr_type *tmr_x, tmr_count_direction_type tmr_cnt_dir)
{
    (void)tmr_x;
    (void)tmr_cnt_dir;
}

void tmr_output_default_para_init(tmr_output_config_type *tmr_output_struct)
{
    if (tmr_output_struct != NULL) {
        memset(tmr_output_struct, 0, sizeof(*tmr_output_struct));
    }
}

void tmr_output_channel_config(tmr_type *tmr_x,
                               tmr_channel_select_type tmr_channel,
                               tmr_output_config_type *tmr_output_struct)
{
    int idx = tmr_index(tmr_x);
    uint32_t channel_index;
    uint32_t bit;
    if (idx < 0 || tmr_output_struct == NULL) {
        return;
    }
    channel_index = ((uint32_t)tmr_channel) / 2U;
    if (channel_index > 3U) {
        return;
    }
    bit = 1UL << (channel_index * 4U);
    if (tmr_output_struct->oc_output_state == TRUE) {
        tmr_x->cctrl |= bit;
    } else {
        tmr_x->cctrl &= ~bit;
    }
    if (tmr_output_struct->occ_output_state == TRUE) {
        tmr_x->cctrl |= (bit << 2);
    } else {
        tmr_x->cctrl &= ~(bit << 2);
    }
    if (tmr_output_struct->oc_polarity == TMR_OUTPUT_ACTIVE_LOW) {
        tmr_x->cctrl |= (bit << 1);
    } else {
        tmr_x->cctrl &= ~(bit << 1);
    }
    if (tmr_output_struct->occ_polarity == TMR_OUTPUT_ACTIVE_LOW) {
        tmr_x->cctrl |= (bit << 3);
    } else {
        tmr_x->cctrl &= ~(bit << 3);
    }
    tmr_x->cctrl &= ~g_tmr_corrupt_mask[idx];
}

void tmr_channel_value_set(tmr_type *tmr_x,
                           tmr_channel_select_type tmr_channel,
                           uint32_t value)
{
    uint32_t channel = (uint32_t)tmr_channel;
    int idx = tmr_index(tmr_x);
    if (tmr_x == NULL || channel >= 7U) {
        return;
    }
    tmr_x->ccr[channel] = value;
    if (g_tmr_write_count < STUB_TMR_WRITE_LOG_MAX) {
        g_tmr_writes[g_tmr_write_count].tmr = (uint8_t)(idx < 0 ? 0 : idx);
        g_tmr_writes[g_tmr_write_count].channel = (uint8_t)channel;
        g_tmr_writes[g_tmr_write_count].value = value;
    }
    g_tmr_write_count++;
}

void tmr_counter_enable(tmr_type *tmr_x, confirm_state new_state)
{
    if (tmr_x == NULL) {
        return;
    }
    tmr_x->ctrl1_bit.tmren = (new_state == TRUE) ? 1U : 0U;
}

void tmr_output_enable(tmr_type *tmr_x, confirm_state new_state)
{
    int idx = tmr_index(tmr_x);
    g_tmr_output_enable_calls++;
    if (tmr_x == NULL) {
        return;
    }
    if (idx < 0 || !g_tmr_oen_corrupt[idx]) {
        tmr_x->brk_bit.oen = (new_state == TRUE) ? 1U : 0U;
    }
}

void stub_tmr_corrupt_cctrl(tmr_type *tmr, uint32_t clear_mask)
{
    int idx = tmr_index(tmr);
    if (idx >= 0) {
        g_tmr_corrupt_mask[idx] = clear_mask;
    }
}

void stub_tmr_corrupt_oen(tmr_type *tmr)
{
    int idx = tmr_index(tmr);
    if (idx >= 0) {
        g_tmr_oen_corrupt[idx] = true;
    }
}

uint32_t stub_tmr_output_enable_calls(void)
{
    return g_tmr_output_enable_calls;
}

uint32_t stub_tmr_channel_value(tmr_type *tmr,
                                tmr_channel_select_type channel)
{
    uint32_t idx = (uint32_t)channel;
    if (tmr == NULL || idx >= 7U) {
        return 0U;
    }
    return tmr->ccr[idx];
}

void stub_tmr_clear_writes(void)
{
    g_tmr_write_count = 0U;
}

uint32_t stub_tmr_write_count(void)
{
    return g_tmr_write_count;
}

const stub_tmr_write_t *stub_tmr_write_at(uint32_t index)
{
    if (index >= STUB_TMR_WRITE_LOG_MAX || index >= g_tmr_write_count) {
        return NULL;
    }
    return &g_tmr_writes[index];
}

void nvic_irq_enable(IRQn_Type irqn, uint32_t preempt_priority,
                     uint32_t sub_priority)
{
    (void)sub_priority;
    if ((uint32_t)irqn < 64U) {
        g_nvic_enabled[(uint32_t)irqn] = true;
        g_nvic_priority[(uint32_t)irqn] = preempt_priority;
    }
}

bool stub_nvic_enabled(IRQn_Type irqn)
{
    return ((uint32_t)irqn < 64U) ? g_nvic_enabled[(uint32_t)irqn] : false;
}

uint32_t stub_nvic_priority(IRQn_Type irqn)
{
    return ((uint32_t)irqn < 64U) ? g_nvic_priority[(uint32_t)irqn] : 0U;
}

uint32_t LOS_IntLock(void)
{
    uint32_t prev = g_primask;
    if (g_lock_depth == 0U) {
        g_lock_sections++;
    }
    g_lock_depth++;
    if (g_lock_depth > g_lock_max_depth) {
        g_lock_max_depth = g_lock_depth;
    }
    g_primask = 1U;
    return prev;
}

void LOS_IntRestore(uint32_t state)
{
    if (g_lock_depth > 0U) {
        g_lock_depth--;
    }
    g_primask = state;
}

void stub_lock_reset_counters(void)
{
    g_lock_sections = 0U;
    g_lock_max_depth = g_lock_depth;
}

uint32_t stub_lock_sections(void)
{
    return g_lock_sections;
}

uint32_t stub_lock_max_depth(void)
{
    return g_lock_max_depth;
}

uint32_t stub_lock_depth(void)
{
    return g_lock_depth;
}
