#ifndef SAMPLING_STUB_AT32F403A_407_H
#define SAMPLING_STUB_AT32F403A_407_H

#include <stdint.h>

typedef volatile uint32_t __IO;

typedef enum { RESET = 0, SET = !RESET } flag_status;
typedef enum { AT_FALSE = 0, AT_TRUE = !AT_FALSE } confirm_state;
typedef enum { ERROR = 0, SUCCESS = !ERROR } error_status;

#endif
