#ifndef AT32F403A_407_MOTION_STUB_H
#define AT32F403A_407_MOTION_STUB_H

#include <stdint.h>

typedef enum { RESET = 0, SET = !RESET } flag_status;
typedef enum { AT_FALSE = 0, AT_TRUE = !AT_FALSE } confirm_state;
#define TRUE AT_TRUE
#define FALSE AT_FALSE

typedef enum {
    EXINT0_IRQn = 6,
    EXINT2_IRQn = 8,
    EXINT9_5_IRQn = 23,
    EXINT15_10_IRQn = 40,
} IRQn_Type;

#endif
