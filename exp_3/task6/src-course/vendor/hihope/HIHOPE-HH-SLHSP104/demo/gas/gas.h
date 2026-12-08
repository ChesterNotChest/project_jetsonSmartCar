#ifndef __GAS_H__
#define __GAS_H__

#include <stdint.h>

/* Returned when the ADC conversion does not complete in time. */
#define GAS_INVALID 0xFFFFU

void gas_init(void);
uint16_t gas_get_data(void);

#endif /* __GAS_H__ */
