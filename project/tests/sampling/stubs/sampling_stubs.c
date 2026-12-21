#include "sampling_stubs.h"

#include <string.h>

#include "los_interrupt.h"
#include "platform/route_car_resources.h"
#include "sampling.h"

#define STUB_QUEUE_MAX 8U
#define STUB_MSG_MAX 64U

typedef struct {
    bool used;
    uint32_t capacity;
    uint32_t msg_size;
    const char *name;
    uint8_t data[STUB_QUEUE_MAX][STUB_MSG_MAX];
    uint32_t head;
    uint32_t tail;
    uint32_t count;
} stub_queue_t;

typedef struct {
    bool used;
    bool locked;
    const char *name;
} stub_mutex_t;

typedef struct {
    bool configured[5][16];
    gpio_mode_type mode[5][16];
    gpio_pull_type pull[5][16];
    gpio_output_type out_type[5][16];
    gpio_drive_type drive[5][16];
    bool level[5][16];
} stub_gpio_state_t;

typedef struct {
    uint32_t clocks;
    uint32_t adc_div;
    uint32_t adc_div_set_calls;
    uint32_t clocks_freq_calls;
    uint32_t sclk_freq;
    uint32_t ahb_freq;
    uint32_t apb2_freq;
    uint32_t apb1_freq;
} stub_clock_state_t;

typedef struct {
    bool configured;
    bool enabled;
    bool stalled;
    uint32_t period;
    uint32_t div;
    uint32_t reset_calls;
    uint32_t read_count;
    uint32_t counter_base;
    uint32_t count_dir;
    uint32_t clock_div;
} stub_tmr_state_t;

typedef struct {
    bool calibration_init_stuck;
    bool calibration_start_stuck;
    uint32_t calibration_init_calls;
    uint32_t calibration_start_calls;
    uint32_t calibration_init_polls;
    uint32_t calibration_start_polls;
    uint32_t base_config_calls;
    uint32_t base_align;
    uint32_t base_length;
    uint32_t combine_mode;
    bool enabled;
    uint32_t trigger_select_calls;
    uint32_t trigger_select_source;
    bool trigger_select_enabled;
    uint16_t raw[9];
    bool never_complete[9];
    uint32_t complete_after[9];
    uint32_t channel_select_count;
    int32_t last_channel;
    uint32_t last_sampletime;
    uint32_t channel_seq[STUB_ADC_SEQ_MAX];
    uint32_t channel_select_time[STUB_ADC_SEQ_MAX];
    uint32_t trigger_count;
    uint32_t trigger_seq[STUB_ADC_SEQ_MAX];
    uint32_t last_trigger_us;
    uint32_t data_read_count;
    int32_t last_data_channel;
    uint32_t max_lock_depth;
    uint32_t mutex_violations;
    bool pending;
    bool cce_ready;
    uint32_t complete_remaining;
} stub_adc_state_t;

static stub_queue_t g_job_q = {
    .used = true,
    .capacity = SAMPLING_JOB_QUEUE_COUNT,
    .msg_size = SAMPLING_JOB_MAX_BYTES,
    .name = "sample_job_q",
};
static stub_queue_t g_result_q = {
    .used = true,
    .capacity = SAMPLING_RESULT_QUEUE_COUNT,
    .msg_size = SAMPLING_RESULT_MAX_BYTES,
    .name = "sample_result_q",
};
static stub_mutex_t g_adc_mutex = {
    .used = true,
    .locked = false,
    .name = "adc_mutex",
};

static stub_gpio_state_t g_gpio;
static stub_clock_state_t g_clock;
static stub_tmr_state_t g_tmr3;
static stub_adc_state_t g_adc;

static stub_pin_event_t g_pc8_events[STUB_PC8_EVENT_MAX];
static uint32_t g_pc8_event_count;

static osKernelState_t g_kernel_state;
static uint32_t g_tick_hz;
static uint32_t g_tick;
static uint32_t g_virtual_us;
static uint32_t g_us_since_tick;

static uint32_t g_lock_depth;
static uint32_t g_lock_sections;
static uint32_t g_lock_max_depth;

static bool g_mutex_force_fail;
static uint32_t g_mutex_acquire_attempts;
static uint32_t g_mutex_timeouts;
static uint32_t g_mutex_acquires;
static uint32_t g_mutex_releases;

static jmp_buf *g_queue_jump_env;
static uint32_t g_queue_jump_after_calls;
static uint32_t g_queue_get_calls;
static uint32_t g_alloc_calls;
static uint32_t g_timer_max_lock_depth;

static int stub_gpio_port_index(gpio_type *port)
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

static void stub_advance_us_one(void)
{
    g_virtual_us++;
    g_us_since_tick++;
    if (g_us_since_tick >= 1000U) {
        g_us_since_tick -= 1000U;
        g_tick++;
    }
}

void stub_reset(void)
{
    memset(&g_gpio, 0, sizeof(g_gpio));
    memset(&g_clock, 0, sizeof(g_clock));
    g_clock.sclk_freq = 240000000U;
    g_clock.ahb_freq = 240000000U;
    g_clock.apb2_freq = 120000000U;
    g_clock.apb1_freq = 120000000U;
    memset(&g_tmr3, 0, sizeof(g_tmr3));
    memset(&g_adc, 0, sizeof(g_adc));
    memset(g_pc8_events, 0, sizeof(g_pc8_events));
    g_pc8_event_count = 0U;
    g_kernel_state = osKernelRunning;
    g_tick_hz = 1000U;
    g_tick = 0U;
    g_virtual_us = 0U;
    g_us_since_tick = 0U;
    g_lock_depth = 0U;
    g_lock_sections = 0U;
    g_lock_max_depth = 0U;
    g_mutex_force_fail = false;
    g_mutex_acquire_attempts = 0U;
    g_mutex_timeouts = 0U;
    g_mutex_acquires = 0U;
    g_mutex_releases = 0U;
    g_queue_jump_env = NULL;
    g_queue_jump_after_calls = 0U;
    g_queue_get_calls = 0U;
    g_alloc_calls = 0U;
    g_timer_max_lock_depth = 0U;

    memset(g_job_q.data, 0, sizeof(g_job_q.data));
    g_job_q.head = 0U;
    g_job_q.tail = 0U;
    g_job_q.count = 0U;
    g_job_q.used = true;
    g_job_q.capacity = SAMPLING_JOB_QUEUE_COUNT;
    g_job_q.msg_size = SAMPLING_JOB_MAX_BYTES;
    g_job_q.name = "sample_job_q";

    memset(g_result_q.data, 0, sizeof(g_result_q.data));
    g_result_q.head = 0U;
    g_result_q.tail = 0U;
    g_result_q.count = 0U;
    g_result_q.used = true;
    g_result_q.capacity = SAMPLING_RESULT_QUEUE_COUNT;
    g_result_q.msg_size = SAMPLING_RESULT_MAX_BYTES;
    g_result_q.name = "sample_result_q";

    g_adc_mutex.used = true;
    g_adc_mutex.locked = false;
    g_adc_mutex.name = "adc_mutex";
}

/* ---- interrupt critical section model ------------------------------- */
uint32_t LOS_IntLock(void)
{
    uint32_t prev = g_lock_depth;

    g_lock_depth++;
    g_lock_sections++;
    if (g_lock_depth > g_lock_max_depth) {
        g_lock_max_depth = g_lock_depth;
    }
    return prev;
}

void LOS_IntRestore(uint32_t state)
{
    g_lock_depth = state;
}

uint32_t stub_lock_depth(void) { return g_lock_depth; }
uint32_t stub_lock_sections(void) { return g_lock_sections; }
uint32_t stub_lock_max_depth(void) { return g_lock_max_depth; }

void stub_lock_reset_counters(void)
{
    g_lock_sections = 0U;
    g_lock_max_depth = 0U;
}

/* ---- virtual time ---------------------------------------------------- */
uint32_t stub_tick(void) { return g_tick; }
void stub_set_tick(uint32_t tick) { g_tick = tick; }
void stub_set_tick_hz(uint32_t hz) { g_tick_hz = hz; }
void stub_advance_ms(uint32_t ms) { g_tick += ms; }
uint32_t stub_virtual_us(void) { return g_virtual_us; }

/* ---- GPIO ------------------------------------------------------------ */
static void pc8_record_event(bool level)
{
    if (g_pc8_event_count < STUB_PC8_EVENT_MAX) {
        stub_pin_event_t *ev = &g_pc8_events[g_pc8_event_count++];
        ev->time_us = g_virtual_us;
        ev->level = level;
        ev->lock_depth = g_lock_depth;
        ev->adc_mutex_locked = g_adc_mutex.locked;
    }
}

void gpio_default_para_init(gpio_init_type *gpio_init_struct)
{
    gpio_init_struct->gpio_pins = 0xFFFFU;
    gpio_init_struct->gpio_mode = GPIO_MODE_INPUT;
    gpio_init_struct->gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio_init_struct->gpio_pull = GPIO_PULL_NONE;
    gpio_init_struct->gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
}

void gpio_init(gpio_type *gpio_x, gpio_init_type *gpio_init_struct)
{
    int p = stub_gpio_port_index(gpio_x);
    int i;

    if (p < 0 || gpio_init_struct == NULL) {
        return;
    }
    for (i = 0; i < 16; i++) {
        if ((gpio_init_struct->gpio_pins & (1U << i)) != 0U) {
            g_gpio.configured[p][i] = true;
            g_gpio.mode[p][i] = gpio_init_struct->gpio_mode;
            g_gpio.pull[p][i] = gpio_init_struct->gpio_pull;
            g_gpio.out_type[p][i] = gpio_init_struct->gpio_out_type;
            g_gpio.drive[p][i] = gpio_init_struct->gpio_drive_strength;
        }
    }
}

static void gpio_write_pins(gpio_type *gpio_x, uint16_t pins, bool level)
{
    int p = stub_gpio_port_index(gpio_x);
    int i;

    if (p < 0) {
        return;
    }
    for (i = 0; i < 16; i++) {
        if ((pins & (1U << i)) != 0U) {
            g_gpio.level[p][i] = level;
        }
    }
    if (p == 2 && (pins & GPIO_PINS_8) != 0U) {
        pc8_record_event(level);
    }
}

void gpio_bits_set(gpio_type *gpio_x, uint16_t pins)
{
    gpio_write_pins(gpio_x, pins, true);
}

void gpio_bits_reset(gpio_type *gpio_x, uint16_t pins)
{
    gpio_write_pins(gpio_x, pins, false);
}

void gpio_bits_write(gpio_type *gpio_x, uint16_t pins, confirm_state bit_state)
{
    gpio_write_pins(gpio_x, pins, bit_state == AT_TRUE);
}

bool stub_gpio_configured(gpio_type *port, uint16_t pin)
{
    int p = stub_gpio_port_index(port);
    int i;

    if (p < 0) {
        return false;
    }
    for (i = 0; i < 16; i++) {
        if (pin == (uint16_t)(1U << i)) {
            return g_gpio.configured[p][i];
        }
    }
    return false;
}

gpio_mode_type stub_gpio_mode(gpio_type *port, uint16_t pin)
{
    int p = stub_gpio_port_index(port);
    int i;

    if (p < 0) {
        return 0;
    }
    for (i = 0; i < 16; i++) {
        if (pin == (uint16_t)(1U << i)) {
            return g_gpio.mode[p][i];
        }
    }
    return 0;
}

gpio_pull_type stub_gpio_pull(gpio_type *port, uint16_t pin)
{
    int p = stub_gpio_port_index(port);
    int i;

    if (p < 0) {
        return 0;
    }
    for (i = 0; i < 16; i++) {
        if (pin == (uint16_t)(1U << i)) {
            return g_gpio.pull[p][i];
        }
    }
    return 0;
}

gpio_output_type stub_gpio_out_type(gpio_type *port, uint16_t pin)
{
    int p = stub_gpio_port_index(port);
    int i;

    if (p < 0) {
        return 0;
    }
    for (i = 0; i < 16; i++) {
        if (pin == (uint16_t)(1U << i)) {
            return g_gpio.out_type[p][i];
        }
    }
    return 0;
}

bool stub_gpio_level(gpio_type *port, uint16_t pin)
{
    int p = stub_gpio_port_index(port);
    int i;

    if (p < 0) {
        return false;
    }
    for (i = 0; i < 16; i++) {
        if (pin == (uint16_t)(1U << i)) {
            return g_gpio.level[p][i];
        }
    }
    return false;
}

uint32_t stub_pc8_event_count(void) { return g_pc8_event_count; }

const stub_pin_event_t *stub_pc8_event_at(uint32_t index)
{
    if (index >= g_pc8_event_count) {
        return NULL;
    }
    return &g_pc8_events[index];
}

void stub_pc8_clear_events(void) { g_pc8_event_count = 0U; }

/* ---- CRM ------------------------------------------------------------- */
void crm_periph_clock_enable(crm_periph_clock_type value,
                             confirm_state new_state)
{
    if (new_state == AT_TRUE) {
        g_clock.clocks |= value;
    } else {
        g_clock.clocks &= ~value;
    }
}

void crm_adc_clock_div_set(crm_adc_div_type div_value)
{
    g_clock.adc_div = (uint32_t)div_value;
    g_clock.adc_div_set_calls++;
}

void crm_clocks_freq_get(crm_clocks_freq_type *clocks_struct)
{
    g_clock.clocks_freq_calls++;
    if (clocks_struct == NULL) {
        return;
    }
    clocks_struct->sclk_freq = g_clock.sclk_freq;
    clocks_struct->ahb_freq = g_clock.ahb_freq;
    clocks_struct->apb2_freq = g_clock.apb2_freq;
    clocks_struct->apb1_freq = g_clock.apb1_freq;
    clocks_struct->adc_freq = 20000000U;
}

void stub_crm_set_clocks(uint32_t sclk_hz, uint32_t ahb_hz,
                         uint32_t apb2_hz, uint32_t apb1_hz)
{
    g_clock.sclk_freq = sclk_hz;
    g_clock.ahb_freq = ahb_hz;
    g_clock.apb2_freq = apb2_hz;
    g_clock.apb1_freq = apb1_hz;
}

bool stub_clock_enabled(crm_periph_clock_type clock)
{
    return (g_clock.clocks & clock) != 0U;
}
uint32_t stub_adc_div_get(void) { return g_clock.adc_div; }
uint32_t stub_adc_div_set_calls(void) { return g_clock.adc_div_set_calls; }
uint32_t stub_clocks_freq_calls(void) { return g_clock.clocks_freq_calls; }

/* ---- TMR3 ------------------------------------------------------------ */
void tmr_reset(tmr_type *tmr_x)
{
    (void)tmr_x;
    g_tmr3.reset_calls++;
    g_tmr3.configured = false;
    g_tmr3.enabled = false;
    g_tmr3.period = 0U;
    g_tmr3.div = 0U;
    g_tmr3.counter_base = 0U;
}

void tmr_base_init(tmr_type *tmr_x, uint32_t tmr_pr, uint32_t tmr_div)
{
    (void)tmr_x;
    g_tmr3.period = tmr_pr;
    g_tmr3.div = tmr_div;
    g_tmr3.configured = true;
}

void tmr_cnt_dir_set(tmr_type *tmr_x, tmr_count_mode_type tmr_cnt_dir)
{
    (void)tmr_x;
    g_tmr3.count_dir = (uint32_t)tmr_cnt_dir;
}

void tmr_clock_source_div_set(tmr_type *tmr_x,
                              tmr_clock_division_type tmr_clock_div)
{
    (void)tmr_x;
    g_tmr3.clock_div = (uint32_t)tmr_clock_div;
}

void tmr_counter_value_set(tmr_type *tmr_x, uint32_t tmr_cnt_value)
{
    (void)tmr_x;
    g_tmr3.counter_base = tmr_cnt_value;
}

uint32_t tmr_counter_value_get(tmr_type *tmr_x)
{
    (void)tmr_x;
    g_tmr3.read_count++;
    if (g_lock_depth > g_timer_max_lock_depth) {
        g_timer_max_lock_depth = g_lock_depth;
    }
    if (!g_tmr3.stalled) {
        stub_advance_us_one();
    }
    return (uint16_t)(g_tmr3.counter_base + g_virtual_us);
}

void tmr_counter_enable(tmr_type *tmr_x, confirm_state new_state)
{
    (void)tmr_x;
    g_tmr3.enabled = (new_state == AT_TRUE);
}

bool stub_tmr3_configured(void) { return g_tmr3.configured; }
bool stub_tmr3_enabled(void) { return g_tmr3.enabled; }
uint32_t stub_tmr3_period(void) { return g_tmr3.period; }
uint32_t stub_tmr3_div(void) { return g_tmr3.div; }
uint32_t stub_tmr3_reset_calls(void) { return g_tmr3.reset_calls; }
uint32_t stub_tmr3_read_count(void) { return g_tmr3.read_count; }
uint32_t stub_tmr3_max_lock_depth(void) { return g_timer_max_lock_depth; }
uint32_t stub_tmr3_count_dir(void) { return g_tmr3.count_dir; }
uint32_t stub_tmr3_clock_div(void) { return g_tmr3.clock_div; }

void stub_tmr3_set_stalled(bool stalled)
{
    g_tmr3.stalled = stalled;
}

/* ---- ADC2 ------------------------------------------------------------ */
static void adc_record_mutex_state(void)
{
    if (g_lock_depth > g_adc.max_lock_depth) {
        g_adc.max_lock_depth = g_lock_depth;
    }
    if (!g_adc_mutex.locked) {
        g_adc.mutex_violations++;
    }
}

void adc_combine_mode_select(adc_combine_mode_type combine_mode)
{
    g_adc.combine_mode = (uint32_t)combine_mode;
}

void adc_base_default_para_init(adc_base_config_type *adc_base_struct)
{
    if (adc_base_struct == NULL) {
        return;
    }
    adc_base_struct->sequence_mode = AT_FALSE;
    adc_base_struct->repeat_mode = AT_FALSE;
    adc_base_struct->data_align = ADC_RIGHT_ALIGNMENT;
    adc_base_struct->ordinary_channel_length = 1U;
}

void adc_base_config(adc_type *adc_x, adc_base_config_type *adc_base_struct)
{
    (void)adc_x;
    g_adc.base_config_calls++;
    if (adc_base_struct == NULL) {
        return;
    }
    g_adc.base_align = (uint32_t)adc_base_struct->data_align;
    g_adc.base_length = adc_base_struct->ordinary_channel_length;
}

void adc_enable(adc_type *adc_x, confirm_state new_state)
{
    (void)adc_x;
    g_adc.enabled = (new_state == AT_TRUE);
}

void adc_calibration_init(adc_type *adc_x)
{
    (void)adc_x;
    g_adc.calibration_init_calls++;
}

flag_status adc_calibration_init_status_get(adc_type *adc_x)
{
    (void)adc_x;
    g_adc.calibration_init_polls++;
    return g_adc.calibration_init_stuck ? SET : RESET;
}

void adc_calibration_start(adc_type *adc_x)
{
    (void)adc_x;
    g_adc.calibration_start_calls++;
}

flag_status adc_calibration_status_get(adc_type *adc_x)
{
    (void)adc_x;
    g_adc.calibration_start_polls++;
    return g_adc.calibration_start_stuck ? SET : RESET;
}

void adc_ordinary_channel_set(adc_type *adc_x,
                              adc_channel_select_type adc_channel,
                              uint8_t adc_sequence,
                              adc_sampletime_select_type adc_sampletime)
{
    (void)adc_x;
    (void)adc_sequence;
    adc_record_mutex_state();
    g_adc.last_channel = (int32_t)adc_channel;
    g_adc.last_sampletime = (uint32_t)adc_sampletime;
    if (g_adc.channel_select_count < STUB_ADC_SEQ_MAX) {
        g_adc.channel_seq[g_adc.channel_select_count] = (uint32_t)adc_channel;
        g_adc.channel_select_time[g_adc.channel_select_count] = g_virtual_us;
    }
    g_adc.channel_select_count++;
}

void adc_ordinary_conversion_trigger_set(
    adc_type *adc_x, adc_ordinary_trig_select_type adc_ordinary_trig,
    confirm_state new_state)
{
    (void)adc_x;
    g_adc.trigger_select_calls++;
    g_adc.trigger_select_source = (uint32_t)adc_ordinary_trig;
    g_adc.trigger_select_enabled = (new_state == AT_TRUE);
}

void adc_ordinary_software_trigger_enable(adc_type *adc_x,
                                          confirm_state new_state)
{
    (void)adc_x;
    if (new_state != AT_TRUE) {
        return;
    }
    adc_record_mutex_state();
    g_adc.pending = true;
    g_adc.cce_ready = false;
    g_adc.complete_remaining = 0U;
    g_adc.last_trigger_us = g_virtual_us;
    if (g_adc.last_channel >= 4 && g_adc.last_channel <= 8) {
        uint32_t ch = (uint32_t)g_adc.last_channel;
        if (!g_adc.never_complete[ch]) {
            g_adc.complete_remaining = g_adc.complete_after[ch];
            if (g_adc.complete_remaining == 0U) {
                g_adc.cce_ready = true;
            }
        }
        if (g_adc.trigger_count < STUB_ADC_SEQ_MAX) {
            g_adc.trigger_seq[g_adc.trigger_count] = ch;
        }
    }
    g_adc.trigger_count++;
}

uint16_t adc_ordinary_conversion_data_get(adc_type *adc_x)
{
    (void)adc_x;
    adc_record_mutex_state();
    g_adc.data_read_count++;
    g_adc.last_data_channel = g_adc.last_channel;
    if (g_adc.last_channel >= 4 && g_adc.last_channel <= 8) {
        return g_adc.raw[(uint32_t)g_adc.last_channel];
    }
    return 0U;
}

flag_status adc_flag_get(adc_type *adc_x, uint8_t adc_flag)
{
    (void)adc_x;
    adc_record_mutex_state();
    if (adc_flag != ADC_CCE_FLAG || !g_adc.pending) {
        return RESET;
    }
    if (g_adc.last_channel >= 4 && g_adc.last_channel <= 8) {
        uint32_t ch = (uint32_t)g_adc.last_channel;
        if (g_adc.never_complete[ch]) {
            return RESET;
        }
    }
    if (!g_adc.cce_ready) {
        if (g_adc.complete_remaining > 0U) {
            g_adc.complete_remaining--;
        }
        if (g_adc.complete_remaining == 0U) {
            g_adc.cce_ready = true;
        }
    }
    return g_adc.cce_ready ? SET : RESET;
}

void adc_flag_clear(adc_type *adc_x, uint32_t adc_flag)
{
    (void)adc_x;
    adc_record_mutex_state();
    if ((adc_flag & ADC_CCE_FLAG) != 0U) {
        g_adc.pending = false;
        g_adc.cce_ready = false;
        g_adc.complete_remaining = 0U;
    }
}

void stub_adc_set_raw(uint8_t channel, uint16_t raw)
{
    if (channel <= 8U) {
        g_adc.raw[channel] = raw;
    }
}

void stub_adc_set_never_complete(uint8_t channel, bool never)
{
    if (channel <= 8U) {
        g_adc.never_complete[channel] = never;
    }
}

void stub_adc_set_complete_after(uint8_t channel, uint32_t polls)
{
    if (channel <= 8U) {
        g_adc.complete_after[channel] = polls;
    }
}

void stub_adc_set_calibration_init_stuck(bool stuck)
{
    g_adc.calibration_init_stuck = stuck;
}

void stub_adc_set_calibration_start_stuck(bool stuck)
{
    g_adc.calibration_start_stuck = stuck;
}

uint32_t stub_adc_calibration_init_calls(void)
{
    return g_adc.calibration_init_calls;
}
uint32_t stub_adc_calibration_start_calls(void)
{
    return g_adc.calibration_start_calls;
}
uint32_t stub_adc_calibration_init_polls(void)
{
    return g_adc.calibration_init_polls;
}
uint32_t stub_adc_calibration_start_polls(void)
{
    return g_adc.calibration_start_polls;
}
uint32_t stub_adc_channel_select_count(void)
{
    return g_adc.channel_select_count;
}
int32_t stub_adc_last_channel(void) { return g_adc.last_channel; }
uint32_t stub_adc_last_sampletime(void) { return g_adc.last_sampletime; }

uint32_t stub_adc_channel_select_seq(uint32_t index)
{
    if (index >= STUB_ADC_SEQ_MAX) {
        return 0U;
    }
    return g_adc.channel_seq[index];
}

uint32_t stub_adc_channel_select_us(uint32_t index)
{
    if (index >= STUB_ADC_SEQ_MAX) {
        return 0U;
    }
    return g_adc.channel_select_time[index];
}

uint32_t stub_adc_trigger_count(void) { return g_adc.trigger_count; }

uint32_t stub_adc_trigger_seq_channel(uint32_t index)
{
    if (index >= STUB_ADC_SEQ_MAX) {
        return 0U;
    }
    return g_adc.trigger_seq[index];
}

uint32_t stub_adc_last_trigger_us(void) { return g_adc.last_trigger_us; }
uint32_t stub_adc_data_read_count(void) { return g_adc.data_read_count; }
int32_t stub_adc_last_data_channel(void) { return g_adc.last_data_channel; }
uint32_t stub_adc_max_lock_depth(void) { return g_adc.max_lock_depth; }
uint32_t stub_adc_mutex_violations(void) { return g_adc.mutex_violations; }
uint32_t stub_adc_base_config_calls(void) { return g_adc.base_config_calls; }
uint32_t stub_adc_base_align(void) { return g_adc.base_align; }
uint32_t stub_adc_base_length(void) { return g_adc.base_length; }
uint32_t stub_adc_combine_mode(void) { return g_adc.combine_mode; }
bool stub_adc_enabled(void) { return g_adc.enabled; }
uint32_t stub_adc_trigger_select_calls(void)
{
    return g_adc.trigger_select_calls;
}
bool stub_adc_trigger_select_enabled(void)
{
    return g_adc.trigger_select_enabled;
}
uint32_t stub_adc_trigger_select_source(void)
{
    return g_adc.trigger_select_source;
}

/* ---- OS / queues / mutex -------------------------------------------- */
void stub_mutex_force_fail(bool force)
{
    g_mutex_force_fail = force;
}

bool stub_adc_mutex_is_locked(void)
{
    return g_adc_mutex.locked;
}

uint32_t stub_mutex_acquire_attempts(void)
{
    return g_mutex_acquire_attempts;
}
uint32_t stub_mutex_timeouts(void) { return g_mutex_timeouts; }
uint32_t stub_mutex_acquires(void) { return g_mutex_acquires; }
uint32_t stub_mutex_releases(void) { return g_mutex_releases; }

uint32_t osKernelGetTickCount(void) { return g_tick; }
uint32_t osKernelGetTickFreq(void) { return g_tick_hz; }

osStatus_t osDelay(uint32_t ticks)
{
    g_tick += ticks;
    return osOK;
}

osStatus_t osDelayUntil(uint32_t ticks)
{
    if ((int32_t)(ticks - g_tick) > 0) {
        g_tick = ticks;
    }
    return osOK;
}

osThreadId_t osThreadNew(osThreadFunc_t func, void *argument,
                         const osThreadAttr_t *attr)
{
    (void)func;
    (void)argument;
    (void)attr;
    g_alloc_calls++;
    return NULL;
}

osMessageQueueId_t osMessageQueueNew(uint32_t msg_count, uint32_t msg_size,
                                     const osMessageQueueAttr_t *attr)
{
    (void)msg_count;
    (void)msg_size;
    (void)attr;
    g_alloc_calls++;
    return NULL;
}

uint32_t osMessageQueueGetCapacity(osMessageQueueId_t mq_id)
{
    stub_queue_t *q = (stub_queue_t *)mq_id;

    return (q != NULL && q->used) ? q->capacity : 0U;
}

uint32_t osMessageQueueGetMsgSize(osMessageQueueId_t mq_id)
{
    stub_queue_t *q = (stub_queue_t *)mq_id;

    return (q != NULL && q->used) ? q->msg_size : 0U;
}

osStatus_t osMessageQueuePut(osMessageQueueId_t mq_id, const void *msg_ptr,
                             uint8_t msg_prio, uint32_t timeout)
{
    stub_queue_t *q = (stub_queue_t *)mq_id;
    uint32_t copy_len;

    (void)msg_prio;
    if (q == NULL || !q->used || msg_ptr == NULL) {
        return osErrorParameter;
    }
    if (q->count >= q->capacity) {
        if (timeout > 0U) {
            g_tick += timeout;
            return osErrorTimeout;
        }
        return osErrorResource;
    }
    copy_len = q->msg_size;
    if (copy_len > STUB_MSG_MAX) {
        copy_len = STUB_MSG_MAX;
    }
    memset(q->data[q->tail], 0, STUB_MSG_MAX);
    memcpy(q->data[q->tail], msg_ptr, copy_len);
    q->tail = (q->tail + 1U) % STUB_QUEUE_MAX;
    q->count++;
    return osOK;
}

osStatus_t osMessageQueueGet(osMessageQueueId_t mq_id, void *msg_ptr,
                             uint8_t *msg_prio, uint32_t timeout)
{
    stub_queue_t *q = (stub_queue_t *)mq_id;
    uint32_t copy_len;

    (void)msg_prio;
    g_queue_get_calls++;
    if (g_queue_jump_env != NULL &&
        g_queue_get_calls >= g_queue_jump_after_calls) {
        jmp_buf *env = g_queue_jump_env;
        g_queue_jump_env = NULL;
        longjmp(*env, 1);
    }
    if (q == NULL || !q->used || msg_ptr == NULL) {
        return osErrorParameter;
    }
    if (q->count == 0U) {
        if (timeout > 0U) {
            g_tick += timeout;
        }
        return osErrorTimeout;
    }
    copy_len = q->msg_size;
    if (copy_len > STUB_MSG_MAX) {
        copy_len = STUB_MSG_MAX;
    }
    memcpy(msg_ptr, q->data[q->head], copy_len);
    q->head = (q->head + 1U) % STUB_QUEUE_MAX;
    q->count--;
    return osOK;
}

osMutexId_t osMutexNew(const osMutexAttr_t *attr)
{
    (void)attr;
    g_alloc_calls++;
    return NULL;
}

osStatus_t osMutexAcquire(osMutexId_t mutex_id, uint32_t timeout)
{
    stub_mutex_t *m = (stub_mutex_t *)mutex_id;

    g_mutex_acquire_attempts++;
    if (m == NULL || !m->used) {
        return osErrorParameter;
    }
    if (!m->locked && !g_mutex_force_fail) {
        m->locked = true;
        g_mutex_acquires++;
        return osOK;
    }
    g_mutex_timeouts++;
    if (timeout > 0U) {
        g_tick += timeout;
    }
    return osErrorTimeout;
}

osStatus_t osMutexRelease(osMutexId_t mutex_id)
{
    stub_mutex_t *m = (stub_mutex_t *)mutex_id;

    if (m == NULL || !m->used || !m->locked) {
        return osError;
    }
    m->locked = false;
    g_mutex_releases++;
    return osOK;
}

uint32_t stub_os_queue_item_count(osMessageQueueId_t mq_id)
{
    stub_queue_t *q = (stub_queue_t *)mq_id;

    return (q != NULL && q->used) ? q->count : 0U;
}

uint32_t stub_os_queue_get_calls(void) { return g_queue_get_calls; }

void stub_os_arm_queue_get_jump(jmp_buf *env, uint32_t after_calls)
{
    g_queue_jump_env = env;
    g_queue_jump_after_calls = g_queue_get_calls + after_calls;
}

uint32_t stub_os_alloc_calls(void) { return g_alloc_calls; }

/* ---- platform fixed-resource handles used by sampling ---------------- */
osMessageQueueId_t route_car_sample_job_queue(void)
{
    return (osMessageQueueId_t)&g_job_q;
}

osMessageQueueId_t route_car_sample_result_queue(void)
{
    return (osMessageQueueId_t)&g_result_q;
}

osMutexId_t route_car_adc_mutex(void)
{
    return (osMutexId_t)&g_adc_mutex;
}
