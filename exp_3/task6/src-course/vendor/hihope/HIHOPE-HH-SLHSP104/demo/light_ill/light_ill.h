#ifndef __LIGHT_ILL_H__
#define __LIGHT_ILL_H__

#include <stdint.h>

/* Returned when the ADC conversion does not complete in time. */
#define LIGHT_ILL_INVALID 0xFFFFU

void light_init(void);
uint16_t light_get_data(void);

#endif /* __LIGHT_ILL_H__ */
