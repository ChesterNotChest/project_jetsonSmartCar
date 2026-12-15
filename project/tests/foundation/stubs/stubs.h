#ifndef ROUTE_CAR_FOUNDATION_STUBS_H
#define ROUTE_CAR_FOUNDATION_STUBS_H

#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>

#include "cmsis_os2.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_usart.h"

#define STUB_EVENT_MAX 1024
#define STUB_MAX_THREADS 16
#define STUB_MAX_QUEUES 16
#define STUB_MAX_MUTEXES 16
#define STUB_UART_TX_MAX 4096
#define STUB_DELAY_TARGET_MAX 512

typedef enum {
    STUB_EVENT_CLOCK_ENABLE = 0,
    STUB_EVENT_GPIO_INIT,
    STUB_EVENT_GPIO_RESET,
    STUB_EVENT_GPIO_SET,
    STUB_EVENT_GPIO_REMAP,
    STUB_EVENT_THREAD_NEW,
    STUB_EVENT_QUEUE_NEW,
    STUB_EVENT_MUTEX_NEW,
    STUB_EVENT_UART_INIT,
    STUB_EVENT_UART_INTERRUPT,
    STUB_EVENT_NVIC_ENABLE,
    STUB_EVENT_HEAP_INFO,
    STUB_EVENT_MODULE_INIT_MOTION,
    STUB_EVENT_MODULE_INIT_SERIAL,
    STUB_EVENT_MODULE_INIT_SAMPLING,
} stub_event_type_t;

typedef struct {
    stub_event_type_t type;
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t d;
} stub_event_t;

typedef struct {
    bool used;
    osThreadFunc_t entry;
    void *arg;
    osThreadAttr_t attr;
} stub_thread_slot_t;

typedef struct {
    bool used;
    uint32_t count;
    uint32_t msg_size;
    const char *name;
    void *cb_mem;
    uint32_t cb_size;
} stub_queue_slot_t;

typedef struct {
    bool used;
    const char *name;
    void *cb_mem;
    uint32_t cb_size;
} stub_mutex_slot_t;

void stub_reset_all(void);
void stub_record_event(stub_event_type_t type, uint32_t a, uint32_t b,
                       uint32_t c, uint32_t d);
uint32_t stub_event_count(void);
const stub_event_t *stub_event_at(uint32_t index);

/* GPIO / clock / reset state queries. */
int stub_gpio_port_index(gpio_type *port);
bool stub_gpio_is_configured(gpio_type *port, uint16_t pin);
gpio_mode_type stub_gpio_mode(gpio_type *port, uint16_t pin);
gpio_pull_type stub_gpio_pull(gpio_type *port, uint16_t pin);
gpio_output_type stub_gpio_out_type(gpio_type *port, uint16_t pin);
bool stub_gpio_level(gpio_type *port, uint16_t pin);
bool stub_all_motor_pins_low(void);
bool stub_clock_enabled(crm_periph_clock_type clock);
void stub_set_crm_flags(uint32_t flags);
uint32_t stub_get_crm_flags(void);

/* UART hardware stub state. */
void stub_uart_push_rx(uint8_t byte);
void stub_uart_set_error_flags(uint32_t flags, uint8_t byte);
void stub_uart_set_flags(uint32_t flags);
void stub_uart_clear_flags(uint32_t flags);
bool stub_uart_finish_tx(void);
void stub_uart_set_auto_tx(uint32_t polls);
uint32_t stub_uart_baud(void);
uint32_t stub_uart_data_bits(void);
uint32_t stub_uart_stop_bits(void);
uint32_t stub_uart_parity(void);
uint32_t stub_uart_flow(void);
bool stub_uart_tx_enabled(void);
bool stub_uart_rx_enabled(void);
bool stub_uart_usart_enabled(void);
bool stub_uart_irq_enabled(uint32_t interrupt);
bool stub_uart_remap_called(void);
bool stub_uart_mux_enabled(void);
uint32_t stub_uart_nvic_priority(void);
uint32_t stub_uart_nvic_subpriority(void);
uint32_t stub_uart_tx_count(void);
const uint8_t *stub_uart_tx_data(void);
uint32_t stub_uart_flag_gets(void);
uint32_t stub_uart_transmit_calls(void);
void stub_uart_reset_counters(void);
bool stub_uart_tx_contains(const char *text);

/* OS / CMSIS stub state. */
void stub_os_set_fail_create_at(uint32_t create_call);
uint32_t stub_os_create_calls(void);
uint32_t stub_os_thread_count(void);
bool stub_os_thread(uint32_t index, osThreadAttr_t *attr,
                    osThreadFunc_t *entry, void **arg);
uint32_t stub_os_queue_count(void);
bool stub_os_queue(uint32_t index, uint32_t *count, uint32_t *msg_size,
                   const char **name);
uint32_t stub_os_mutex_count(void);
bool stub_os_mutex(uint32_t index, const char **name);
void stub_os_set_kernel_state(osKernelState_t state);
void stub_os_set_tick_hz(uint32_t hz);
void stub_os_set_tick(uint32_t tick);
uint32_t stub_os_tick(void);
void stub_os_reset_time_counters(void);
uint32_t stub_os_delay_calls(void);
uint32_t stub_os_delay_until_calls(void);
uint32_t stub_os_delay_until_target(uint32_t index);
void stub_os_arm_delay_jump(jmp_buf *env, uint32_t after_calls);
void stub_os_arm_delay_until_jump(jmp_buf *env, uint32_t after_calls);
void stub_os_set_heap(uint32_t total, uint32_t used);
uint32_t stub_os_heap_total(void);
uint32_t stub_os_heap_used(void);
uint32_t stub_lock_depth(void);
uint32_t stub_lock_sections(void);
void stub_lock_reset_counters(void);

#endif
