#include "stubs.h"

#include <string.h>

#include "los_interrupt.h"
#include "los_memory.h"
#include "at32f403a_407_misc.h"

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
    uint32_t crm_flags;
    uint32_t remap;
    bool remap_called;
} stub_clock_state_t;

typedef struct {
    uint32_t baud;
    uint32_t data_bits;
    uint32_t stop_bits;
    uint32_t parity;
    uint32_t flow;
    bool tx_enabled;
    bool rx_enabled;
    bool usart_enabled;
    uint32_t interrupts;
    bool nvic_set;
    uint32_t nvic_priority;
    uint32_t nvic_subpriority;
    uint32_t flags;
    uint8_t dt;
    bool tx_busy;
    uint32_t auto_polls;
    uint32_t auto_left;
    uint8_t tx_data[STUB_UART_TX_MAX];
    uint32_t tx_count;
    uint32_t flag_gets;
    uint32_t transmit_calls;
} stub_uart_state_t;

typedef struct {
    uint32_t create_calls;
    uint32_t fail_create_at;
    uint32_t create_seq;
    stub_thread_slot_t threads[STUB_MAX_THREADS];
    uint32_t thread_count;
    stub_queue_slot_t queues[STUB_MAX_QUEUES];
    uint32_t queue_count;
    stub_mutex_slot_t mutexes[STUB_MAX_MUTEXES];
    uint32_t mutex_count;
    osKernelState_t kernel_state;
    uint32_t tick_hz;
    uint32_t tick;
    uint32_t delay_calls;
    uint32_t delay_until_calls;
    uint32_t delay_until_targets[STUB_DELAY_TARGET_MAX];
    jmp_buf *delay_env;
    uint32_t delay_jump_after;
    jmp_buf *delay_until_env;
    uint32_t delay_until_jump_after;
    uint32_t heap_total;
    uint32_t heap_used;
    uint32_t lock_depth;
    uint32_t lock_sections;
    uint32_t lock_max_depth;
} stub_os_state_t;

static stub_event_t g_events[STUB_EVENT_MAX];
static uint32_t g_event_count;
static stub_gpio_state_t g_gpio;
static stub_clock_state_t g_clock;
static stub_uart_state_t g_uart;
static stub_os_state_t g_os;

void stub_record_event(stub_event_type_t type, uint32_t a, uint32_t b,
                       uint32_t c, uint32_t d)
{
    stub_event_t *event;

    if (g_event_count >= STUB_EVENT_MAX) {
        return;
    }
    event = &g_events[g_event_count++];
    event->type = type;
    event->a = a;
    event->b = b;
    event->c = c;
    event->d = d;
}

uint32_t stub_event_count(void)
{
    return g_event_count;
}

const stub_event_t *stub_event_at(uint32_t index)
{
    if (index >= g_event_count) {
        return NULL;
    }
    return &g_events[index];
}

void stub_reset_all(void)
{
    memset(&g_gpio, 0, sizeof(g_gpio));
    memset(&g_clock, 0, sizeof(g_clock));
    memset(&g_uart, 0, sizeof(g_uart));
    memset(&g_os, 0, sizeof(g_os));
    g_event_count = 0U;
    g_uart.flags = USART_TDC_FLAG | USART_TDBE_FLAG;
    g_os.kernel_state = osKernelInactive;
    g_os.tick_hz = 1000U;
    g_os.heap_total = 0x14000U;
    g_os.heap_used = 4096U;
}

int stub_gpio_port_index(gpio_type *port)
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

static void stub_gpio_for_each(gpio_type *port, uint16_t pins,
                               void (*fn)(int port_idx, int pin, void *ctx),
                               void *ctx)
{
    int p = stub_gpio_port_index(port);
    int i;

    if (p < 0) {
        return;
    }
    for (i = 0; i < 16; i++) {
        if ((pins & (uint16_t)(1U << i)) != 0U) {
            fn(p, i, ctx);
        }
    }
}

bool stub_gpio_is_configured(gpio_type *port, uint16_t pin)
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

bool stub_all_motor_pins_low(void)
{
    static const struct {
        gpio_type *port;
        uint16_t pin;
    } pins[] = {
        {GPIOA, GPIO_PINS_0}, {GPIOA, GPIO_PINS_1},
        {GPIOB, GPIO_PINS_10}, {GPIOB, GPIO_PINS_11},
        {GPIOD, GPIO_PINS_14}, {GPIOD, GPIO_PINS_15},
        {GPIOE, GPIO_PINS_5}, {GPIOE, GPIO_PINS_6},
    };
    uint32_t i;

    for (i = 0; i < (uint32_t)(sizeof(pins) / sizeof(pins[0])); i++) {
        if (!stub_gpio_is_configured(pins[i].port, pins[i].pin) ||
            stub_gpio_mode(pins[i].port, pins[i].pin) != GPIO_MODE_OUTPUT ||
            stub_gpio_out_type(pins[i].port, pins[i].pin) != GPIO_OUTPUT_PUSH_PULL ||
            stub_gpio_level(pins[i].port, pins[i].pin)) {
            return false;
        }
    }
    return true;
}

bool stub_clock_enabled(crm_periph_clock_type clock)
{
    return (g_clock.clocks & clock) != 0U;
}

void stub_set_crm_flags(uint32_t flags)
{
    g_clock.crm_flags = flags;
}

uint32_t stub_get_crm_flags(void)
{
    return g_clock.crm_flags;
}

/* ---- AT32 GPIO/CRM/NVIC stubs ----------------------------------------- */
static void gpio_init_cb(int p, int i, void *ctx)
{
    gpio_init_type *cfg = (gpio_init_type *)ctx;
    g_gpio.configured[p][i] = true;
    g_gpio.mode[p][i] = cfg->gpio_mode;
    g_gpio.pull[p][i] = cfg->gpio_pull;
    g_gpio.out_type[p][i] = cfg->gpio_out_type;
    g_gpio.drive[p][i] = cfg->gpio_drive_strength;
    if (cfg->gpio_mode == GPIO_MODE_INPUT) {
        if (cfg->gpio_pull == GPIO_PULL_UP) {
            g_gpio.level[p][i] = true;
        } else if (cfg->gpio_pull == GPIO_PULL_DOWN) {
            g_gpio.level[p][i] = false;
        }
    }
}

static void gpio_reset_cb(int p, int i, void *ctx)
{
    (void)ctx;
    g_gpio.level[p][i] = false;
}

static void gpio_set_cb(int p, int i, void *ctx)
{
    (void)ctx;
    g_gpio.level[p][i] = true;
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

    stub_gpio_for_each(gpio_x, (uint16_t)gpio_init_struct->gpio_pins, gpio_init_cb,
                       gpio_init_struct);
    if (p >= 0) {
        for (i = 0; i < 16; i++) {
            if ((gpio_init_struct->gpio_pins & (1U << i)) != 0U) {
                stub_record_event(STUB_EVENT_GPIO_INIT, (uint32_t)p, (uint32_t)i,
                                  (uint32_t)gpio_init_struct->gpio_mode,
                                  (uint32_t)gpio_init_struct->gpio_pull);
            }
        }
    }
}

void gpio_bits_set(gpio_type *gpio_x, uint16_t pins)
{
    int p = stub_gpio_port_index(gpio_x);
    stub_gpio_for_each(gpio_x, pins, gpio_set_cb, NULL);
    if (p >= 0) {
        stub_record_event(STUB_EVENT_GPIO_SET, (uint32_t)p, pins, 0U, 0U);
    }
}

void gpio_bits_reset(gpio_type *gpio_x, uint16_t pins)
{
    int p = stub_gpio_port_index(gpio_x);
    stub_gpio_for_each(gpio_x, pins, gpio_reset_cb, NULL);
    if (p >= 0) {
        stub_record_event(STUB_EVENT_GPIO_RESET, (uint32_t)p, pins, 0U, 0U);
    }
}

void gpio_bits_write(gpio_type *gpio_x, uint16_t pins, confirm_state bit_state)
{
    if (bit_state == AT_TRUE) {
        gpio_bits_set(gpio_x, pins);
    } else {
        gpio_bits_reset(gpio_x, pins);
    }
}

flag_status gpio_input_data_bit_read(gpio_type *gpio_x, uint16_t pins)
{
    int p = stub_gpio_port_index(gpio_x);
    int i;

    if (p < 0) {
        return RESET;
    }
    for (i = 0; i < 16; i++) {
        if (pins == (uint16_t)(1U << i)) {
            return g_gpio.level[p][i] ? SET : RESET;
        }
    }
    return RESET;
}

void gpio_pin_remap_config(uint32_t gpio_remap, confirm_state new_state)
{
    if (gpio_remap == USART1_MUX) {
        g_clock.remap_called = true;
        g_clock.remap = (new_state == AT_TRUE) ? gpio_remap : 0U;
    }
    stub_record_event(STUB_EVENT_GPIO_REMAP, gpio_remap, (uint32_t)new_state, 0U, 0U);
}

void crm_periph_clock_enable(crm_periph_clock_type value, confirm_state new_state)
{
    if (new_state == AT_TRUE) {
        g_clock.clocks |= value;
    } else {
        g_clock.clocks &= ~value;
    }
    stub_record_event(STUB_EVENT_CLOCK_ENABLE, value, (uint32_t)new_state, 0U, 0U);
}

flag_status crm_flag_get(uint32_t flag)
{
    return (g_clock.crm_flags & flag) != 0U ? SET : RESET;
}

void crm_flag_clear(uint32_t flag)
{
    g_clock.crm_flags &= ~flag;
}

void nvic_irq_enable(IRQn_Type irqn, uint32_t preempt_priority, uint32_t sub_priority)
{
    if (irqn == USART1_IRQn) {
        g_uart.nvic_set = true;
        g_uart.nvic_priority = preempt_priority;
        g_uart.nvic_subpriority = sub_priority;
    }
    stub_record_event(STUB_EVENT_NVIC_ENABLE, (uint32_t)irqn, preempt_priority,
                      sub_priority, 0U);
}

/* ---- USART stubs ------------------------------------------------------- */
void usart_reset(usart_type *usart_x)
{
    (void)usart_x;
    uint32_t auto_polls = g_uart.auto_polls;
    memset(&g_uart, 0, sizeof(g_uart));
    g_uart.auto_polls = auto_polls;
    g_uart.flags = USART_TDC_FLAG | USART_TDBE_FLAG;
}

void stub_uart_push_rx(uint8_t byte)
{
    g_uart.flags |= USART_RDBF_FLAG;
    g_uart.dt = byte;
}

void stub_uart_set_error_flags(uint32_t flags, uint8_t byte)
{
    g_uart.flags |= flags;
    g_uart.dt = byte;
}

void stub_uart_set_flags(uint32_t flags)
{
    g_uart.flags |= flags;
}

void stub_uart_clear_flags(uint32_t flags)
{
    g_uart.flags &= ~flags;
}

bool stub_uart_finish_tx(void)
{
    if (!g_uart.tx_busy) {
        return false;
    }
    g_uart.flags |= USART_TDC_FLAG | USART_TDBE_FLAG;
    g_uart.tx_busy = false;
    g_uart.auto_left = 0U;
    return true;
}

void stub_uart_set_auto_tx(uint32_t polls)
{
    g_uart.auto_polls = polls;
}

void usart_init(usart_type *usart_x, uint32_t baud_rate,
                usart_data_bit_num_type data_bit,
                usart_stop_bit_num_type stop_bit)
{
    (void)usart_x;
    g_uart.baud = baud_rate;
    g_uart.data_bits = data_bit;
    g_uart.stop_bits = stop_bit;
    stub_record_event(STUB_EVENT_UART_INIT, baud_rate, data_bit, stop_bit, 0U);
}

void usart_parity_selection_config(usart_type *usart_x,
                                   usart_parity_selection_type parity)
{
    (void)usart_x;
    g_uart.parity = parity;
}

void usart_hardware_flow_control_set(usart_type *usart_x,
                                     usart_hardware_flow_control_type flow_state)
{
    (void)usart_x;
    g_uart.flow = flow_state;
}

void usart_transmitter_enable(usart_type *usart_x, confirm_state new_state)
{
    (void)usart_x;
    g_uart.tx_enabled = (new_state == AT_TRUE);
}

void usart_receiver_enable(usart_type *usart_x, confirm_state new_state)
{
    (void)usart_x;
    g_uart.rx_enabled = (new_state == AT_TRUE);
}

void usart_interrupt_enable(usart_type *usart_x, uint32_t usart_int,
                            confirm_state new_state)
{
    (void)usart_x;
    if (new_state == AT_TRUE) {
        g_uart.interrupts |= usart_int;
    } else {
        g_uart.interrupts &= ~usart_int;
    }
    stub_record_event(STUB_EVENT_UART_INTERRUPT, usart_int, (uint32_t)new_state, 0U, 0U);
}

void usart_enable(usart_type *usart_x, confirm_state new_state)
{
    (void)usart_x;
    g_uart.usart_enabled = (new_state == AT_TRUE);
}

void usart_data_transmit(usart_type *usart_x, uint16_t data)
{
    (void)usart_x;
    g_uart.transmit_calls++;
    if (g_uart.tx_count < STUB_UART_TX_MAX) {
        g_uart.tx_data[g_uart.tx_count++] = (uint8_t)(data & 0xFFU);
    }
    g_uart.dt = (uint8_t)(data & 0xFFU);
    g_uart.flags &= ~(USART_TDC_FLAG | USART_TDBE_FLAG);
    g_uart.tx_busy = true;
    g_uart.auto_left = g_uart.auto_polls;
}

uint16_t usart_data_receive(usart_type *usart_x)
{
    uint16_t value = g_uart.dt;
    (void)usart_x;
    g_uart.flags &= ~(USART_RDBF_FLAG | USART_PERR_FLAG | USART_FERR_FLAG |
                      USART_NERR_FLAG | USART_ROERR_FLAG);
    return value;
}

flag_status usart_flag_get(usart_type *usart_x, uint32_t flag)
{
    (void)usart_x;
    g_uart.flag_gets++;
    if (flag == USART_TDC_FLAG && g_uart.tx_busy && g_uart.auto_left > 0U) {
        g_uart.auto_left--;
        if (g_uart.auto_left == 0U) {
            g_uart.flags |= USART_TDC_FLAG | USART_TDBE_FLAG;
            g_uart.tx_busy = false;
        }
    }
    return (g_uart.flags & flag) != 0U ? SET : RESET;
}

void usart_flag_clear(usart_type *usart_x, uint32_t flag)
{
    (void)usart_x;
    g_uart.flags &= ~flag;
}

uint32_t stub_uart_baud(void) { return g_uart.baud; }
uint32_t stub_uart_data_bits(void) { return g_uart.data_bits; }
uint32_t stub_uart_stop_bits(void) { return g_uart.stop_bits; }
uint32_t stub_uart_parity(void) { return g_uart.parity; }
uint32_t stub_uart_flow(void) { return g_uart.flow; }
bool stub_uart_tx_enabled(void) { return g_uart.tx_enabled; }
bool stub_uart_rx_enabled(void) { return g_uart.rx_enabled; }
bool stub_uart_usart_enabled(void) { return g_uart.usart_enabled; }

bool stub_uart_irq_enabled(uint32_t interrupt)
{
    return (g_uart.interrupts & interrupt) != 0U;
}

bool stub_uart_remap_called(void) { return g_clock.remap_called; }
bool stub_uart_mux_enabled(void) { return g_clock.remap != 0U; }
uint32_t stub_uart_nvic_priority(void) { return g_uart.nvic_priority; }
uint32_t stub_uart_nvic_subpriority(void) { return g_uart.nvic_subpriority; }
uint32_t stub_uart_tx_count(void) { return g_uart.tx_count; }
const uint8_t *stub_uart_tx_data(void) { return g_uart.tx_data; }
uint32_t stub_uart_flag_gets(void) { return g_uart.flag_gets; }
uint32_t stub_uart_transmit_calls(void) { return g_uart.transmit_calls; }

void stub_uart_reset_counters(void)
{
    g_uart.tx_count = 0U;
    g_uart.flag_gets = 0U;
    g_uart.transmit_calls = 0U;
}

bool stub_uart_tx_contains(const char *text)
{
    size_t n = strlen(text);
    uint32_t i;

    if (n == 0U || n > g_uart.tx_count) {
        return false;
    }
    for (i = 0U; i + n <= g_uart.tx_count; i++) {
        if (memcmp(g_uart.tx_data + i, text, n) == 0) {
            return true;
        }
    }
    return false;
}

/* ---- OS / CMSIS / LiteOS stubs ---------------------------------------- */
void stub_os_set_fail_create_at(uint32_t create_call)
{
    g_os.fail_create_at = create_call;
}

uint32_t stub_os_create_calls(void)
{
    return g_os.create_calls;
}

uint32_t stub_os_thread_count(void) { return g_os.thread_count; }
uint32_t stub_os_queue_count(void) { return g_os.queue_count; }
uint32_t stub_os_mutex_count(void) { return g_os.mutex_count; }

bool stub_os_thread(uint32_t index, osThreadAttr_t *attr,
                    osThreadFunc_t *entry, void **arg)
{
    if (index >= g_os.thread_count || !g_os.threads[index].used) {
        return false;
    }
    if (attr != NULL) {
        *attr = g_os.threads[index].attr;
    }
    if (entry != NULL) {
        *entry = g_os.threads[index].entry;
    }
    if (arg != NULL) {
        *arg = g_os.threads[index].arg;
    }
    return true;
}

bool stub_os_queue(uint32_t index, uint32_t *count, uint32_t *msg_size,
                   const char **name)
{
    if (index >= g_os.queue_count || !g_os.queues[index].used) {
        return false;
    }
    if (count != NULL) {
        *count = g_os.queues[index].count;
    }
    if (msg_size != NULL) {
        *msg_size = g_os.queues[index].msg_size;
    }
    if (name != NULL) {
        *name = g_os.queues[index].name;
    }
    return true;
}

bool stub_os_mutex(uint32_t index, const char **name)
{
    if (index >= g_os.mutex_count || !g_os.mutexes[index].used) {
        return false;
    }
    if (name != NULL) {
        *name = g_os.mutexes[index].name;
    }
    return true;
}

osThreadId_t osThreadNew(osThreadFunc_t func, void *argument,
                         const osThreadAttr_t *attr)
{
    uint32_t seq = ++g_os.create_calls;
    stub_thread_slot_t *slot;

    if (func == NULL || attr == NULL) {
        return NULL;
    }
    if (g_os.fail_create_at != 0U && seq == g_os.fail_create_at) {
        return NULL;
    }
    if (g_os.thread_count >= STUB_MAX_THREADS) {
        return NULL;
    }
    slot = &g_os.threads[g_os.thread_count++];
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->entry = func;
    slot->arg = argument;
    slot->attr = *attr;
    g_os.create_seq++;
    stub_record_event(STUB_EVENT_THREAD_NEW, seq, (uint32_t)attr->priority,
                      attr->stack_size, attr->stack_mem != NULL ? 1U : 0U);
    return (osThreadId_t)slot;
}

osMessageQueueId_t osMessageQueueNew(uint32_t msg_count, uint32_t msg_size,
                                     const osMessageQueueAttr_t *attr)
{
    uint32_t seq = ++g_os.create_calls;
    stub_queue_slot_t *slot;

    if (msg_count == 0U || msg_size == 0U) {
        return NULL;
    }
    if (g_os.fail_create_at != 0U && seq == g_os.fail_create_at) {
        return NULL;
    }
    if (g_os.queue_count >= STUB_MAX_QUEUES) {
        return NULL;
    }
    slot = &g_os.queues[g_os.queue_count++];
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->count = msg_count;
    slot->msg_size = msg_size;
    slot->name = attr != NULL ? attr->name : NULL;
    slot->cb_mem = attr != NULL ? attr->cb_mem : NULL;
    slot->cb_size = attr != NULL ? attr->cb_size : 0U;
    /* Model LiteOS LOS_QueueCreate data allocation: len * (msg_size + 4). */
    g_os.heap_used += msg_count * (msg_size + sizeof(uint32_t));
    g_os.create_seq++;
    stub_record_event(STUB_EVENT_QUEUE_NEW, seq, msg_count, msg_size, 0U);
    return (osMessageQueueId_t)slot;
}

uint32_t osMessageQueueGetCapacity(osMessageQueueId_t mq_id)
{
    stub_queue_slot_t *slot = (stub_queue_slot_t *)mq_id;
    return (slot != NULL && slot->used) ? slot->count : 0U;
}

uint32_t osMessageQueueGetMsgSize(osMessageQueueId_t mq_id)
{
    stub_queue_slot_t *slot = (stub_queue_slot_t *)mq_id;
    return (slot != NULL && slot->used) ? slot->msg_size : 0U;
}

osMutexId_t osMutexNew(const osMutexAttr_t *attr)
{
    uint32_t seq = ++g_os.create_calls;
    stub_mutex_slot_t *slot;

    if (g_os.fail_create_at != 0U && seq == g_os.fail_create_at) {
        return NULL;
    }
    if (g_os.mutex_count >= STUB_MAX_MUTEXES) {
        return NULL;
    }
    slot = &g_os.mutexes[g_os.mutex_count++];
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->name = attr != NULL ? attr->name : NULL;
    slot->cb_mem = attr != NULL ? attr->cb_mem : NULL;
    slot->cb_size = attr != NULL ? attr->cb_size : 0U;
    g_os.create_seq++;
    stub_record_event(STUB_EVENT_MUTEX_NEW, seq, 0U, 0U, 0U);
    return (osMutexId_t)slot;
}

osKernelState_t osKernelGetState(void)
{
    return g_os.kernel_state;
}

uint32_t osKernelGetTickCount(void)
{
    return g_os.tick;
}

uint32_t osKernelGetTickFreq(void)
{
    return g_os.tick_hz;
}

osStatus_t osDelay(uint32_t ticks)
{
    g_os.delay_calls++;
    g_os.tick += ticks;
    if (g_os.delay_env != NULL && g_os.delay_calls >= g_os.delay_jump_after) {
        jmp_buf *env = g_os.delay_env;
        g_os.delay_env = NULL;
        longjmp(*env, 1);
    }
    return osOK;
}

osStatus_t osDelayUntil(uint32_t ticks)
{
    if (g_os.delay_until_calls < STUB_DELAY_TARGET_MAX) {
        g_os.delay_until_targets[g_os.delay_until_calls] = ticks;
    }
    g_os.delay_until_calls++;
    if ((int32_t)(ticks - g_os.tick) > 0) {
        g_os.tick = ticks;
    }
    if (g_os.delay_until_env != NULL &&
        g_os.delay_until_calls >= g_os.delay_until_jump_after) {
        jmp_buf *env = g_os.delay_until_env;
        g_os.delay_until_env = NULL;
        longjmp(*env, 1);
    }
    return osOK;
}

void stub_os_set_kernel_state(osKernelState_t state) { g_os.kernel_state = state; }
void stub_os_set_tick_hz(uint32_t hz) { g_os.tick_hz = hz; }
void stub_os_set_tick(uint32_t tick) { g_os.tick = tick; }
uint32_t stub_os_tick(void) { return g_os.tick; }
uint32_t stub_os_delay_calls(void) { return g_os.delay_calls; }
uint32_t stub_os_delay_until_calls(void) { return g_os.delay_until_calls; }

uint32_t stub_os_delay_until_target(uint32_t index)
{
    if (index >= STUB_DELAY_TARGET_MAX) {
        return 0U;
    }
    return g_os.delay_until_targets[index];
}

void stub_os_reset_time_counters(void)
{
    g_os.delay_calls = 0U;
    g_os.delay_until_calls = 0U;
    memset(g_os.delay_until_targets, 0, sizeof(g_os.delay_until_targets));
}

void stub_os_arm_delay_jump(jmp_buf *env, uint32_t after_calls)
{
    g_os.delay_env = env;
    g_os.delay_jump_after = g_os.delay_calls + after_calls;
}

void stub_os_arm_delay_until_jump(jmp_buf *env, uint32_t after_calls)
{
    g_os.delay_until_env = env;
    g_os.delay_until_jump_after = g_os.delay_until_calls + after_calls;
}

void stub_os_set_heap(uint32_t total, uint32_t used)
{
    g_os.heap_total = total;
    g_os.heap_used = used;
}

uint32_t stub_os_heap_total(void) { return g_os.heap_total; }
uint32_t stub_os_heap_used(void) { return g_os.heap_used; }

uint32_t LOS_IntLock(void)
{
    uint32_t prev = g_os.lock_depth;
    g_os.lock_depth++;
    g_os.lock_sections++;
    if (g_os.lock_depth > g_os.lock_max_depth) {
        g_os.lock_max_depth = g_os.lock_depth;
    }
    return prev;
}

void LOS_IntRestore(uint32_t state)
{
    g_os.lock_depth = state;
}

uint32_t stub_lock_depth(void) { return g_os.lock_depth; }
uint32_t stub_lock_sections(void) { return g_os.lock_sections; }

void stub_lock_reset_counters(void)
{
    g_os.lock_sections = 0U;
    g_os.lock_max_depth = 0U;
}

uint32_t LOS_MemInfoGet(void *pool, LOS_MEM_POOL_STATUS *poolStatus)
{
    (void)pool;
    if (poolStatus == NULL) {
        return 1U;
    }
    memset(poolStatus, 0, sizeof(*poolStatus));
    poolStatus->totalUsedSize = g_os.heap_used;
    poolStatus->totalFreeSize =
        (g_os.heap_total >= g_os.heap_used) ? (g_os.heap_total - g_os.heap_used) : 0U;
    poolStatus->maxFreeNodeSize = poolStatus->totalFreeSize / 2U;
    poolStatus->usedNodeNum = 10U + g_os.create_seq;
    poolStatus->freeNodeNum = 16U;
    stub_record_event(STUB_EVENT_HEAP_INFO, g_os.heap_total, g_os.heap_used, 0U, 0U);
    return 0U;
}

uint32_t LOS_MemPoolSizeGet(const void *pool)
{
    (void)pool;
    return g_os.heap_total;
}
