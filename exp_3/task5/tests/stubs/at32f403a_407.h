#ifndef TEST_AT32F403A_407_H
#define TEST_AT32F403A_407_H

#include <stdint.h>

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef RESET
#define RESET 0
#endif
#ifndef SET
#define SET 1
#endif

typedef int confirm_state;
typedef int flag_status;

uint32_t __get_PRIMASK(void);
void __disable_irq(void);
void __set_PRIMASK(uint32_t state);

#endif
