#ifndef AT32F403A_407_USART_STUB_H
#define AT32F403A_407_USART_STUB_H

#include "at32f403a_407.h"

typedef struct {
    uint32_t dt;
} usart_type;

#define USART1 ((usart_type *)0x40013800UL)

typedef uint32_t usart_data_bit_num_type;
#define USART_DATA_8BITS 0U
#define USART_DATA_9BITS 1U

typedef uint32_t usart_stop_bit_num_type;
#define USART_STOP_1_BIT 0U

typedef uint32_t usart_parity_selection_type;
#define USART_PARITY_NONE 0U

typedef uint32_t usart_hardware_flow_control_type;
#define USART_HARDWARE_FLOW_NONE 0U

#define USART_PERR_FLAG   (1UL << 0)
#define USART_FERR_FLAG   (1UL << 1)
#define USART_NERR_FLAG   (1UL << 2)
#define USART_ROERR_FLAG  (1UL << 3)
#define USART_IDLEF_FLAG  (1UL << 4)
#define USART_RDBF_FLAG   (1UL << 5)
#define USART_TDC_FLAG    (1UL << 6)
#define USART_TDBE_FLAG   (1UL << 7)

#define USART_RDBF_INT (1UL << 0)
#define USART_TDC_INT  (1UL << 1)
#define USART_TDBE_INT (1UL << 2)
#define USART_ERR_INT  (1UL << 3)
#define USART_PERR_INT (1UL << 4)
#define USART_IDLE_INT (1UL << 5)

void usart_init(usart_type *usart_x, uint32_t baud_rate,
                usart_data_bit_num_type data_bit,
                usart_stop_bit_num_type stop_bit);
void usart_parity_selection_config(usart_type *usart_x,
                                   usart_parity_selection_type parity);
void usart_hardware_flow_control_set(usart_type *usart_x,
                                     usart_hardware_flow_control_type flow_state);
void usart_transmitter_enable(usart_type *usart_x, confirm_state new_state);
void usart_receiver_enable(usart_type *usart_x, confirm_state new_state);
void usart_interrupt_enable(usart_type *usart_x, uint32_t usart_int,
                            confirm_state new_state);
void usart_enable(usart_type *usart_x, confirm_state new_state);
void usart_reset(usart_type *usart_x);
void usart_data_transmit(usart_type *usart_x, uint16_t data);
uint16_t usart_data_receive(usart_type *usart_x);
flag_status usart_flag_get(usart_type *usart_x, uint32_t flag);
void usart_flag_clear(usart_type *usart_x, uint32_t flag);

#endif
