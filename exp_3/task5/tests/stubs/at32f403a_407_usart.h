#ifndef TEST_AT32F403A_407_USART_H
#define TEST_AT32F403A_407_USART_H

#include <stdint.h>
#include "at32f403a_407.h"

#define UART7_IRQn 71
#define USART_DATA_8BITS 0U
#define USART_STOP_1_BIT 0U
#define USART_HARDWARE_FLOW_NONE 0U
#define USART_PARITY_NONE 0U
#define USART_RDBF_INT 0x25U
#define USART_IDLE_INT 0x24U
#define USART_PERR_FLAG 0x01U
#define USART_FERR_FLAG 0x02U
#define USART_NERR_FLAG 0x04U
#define USART_ROERR_FLAG 0x08U
#define USART_IDLEF_FLAG 0x10U
#define USART_RDBF_FLAG 0x20U

typedef struct
{
    uint32_t id;
} usart_type;

extern usart_type *UART7;

void usart_init(usart_type *usart_x, uint32_t bound, uint32_t data_bits, uint32_t stop_bits);
void usart_hardware_flow_control_set(usart_type *usart_x, uint32_t flow_state);
void usart_parity_selection_config(usart_type *usart_x, uint32_t parity);
void usart_transmitter_enable(usart_type *usart_x, confirm_state new_state);
void usart_receiver_enable(usart_type *usart_x, confirm_state new_state);
void usart_interrupt_enable(usart_type *usart_x, uint32_t usart_int, confirm_state new_state);
void usart_enable(usart_type *usart_x, confirm_state new_state);
flag_status usart_flag_get(usart_type *usart_x, uint32_t flag);
void usart_flag_clear(usart_type *usart_x, uint32_t flag);
uint16_t usart_data_receive(usart_type *usart_x);
void usart_data_transmit(usart_type *usart_x, uint16_t data);

#endif
