#ifndef AT32F403A_407_STUB_H
#define AT32F403A_407_STUB_H

#include <stdint.h>

typedef enum { RESET = 0, SET = !RESET } flag_status;
typedef enum { AT_FALSE = 0, AT_TRUE = !AT_FALSE } confirm_state;
typedef enum { ERROR = 0, SUCCESS = !ERROR } error_status;

typedef enum {
    EXINT0_IRQn = 6,
    EXINT2_IRQn = 8,
    EXINT9_5_IRQn = 23,
    USART1_IRQn = 37,
    EXINT15_10_IRQn = 40,
} IRQn_Type;

#endif
