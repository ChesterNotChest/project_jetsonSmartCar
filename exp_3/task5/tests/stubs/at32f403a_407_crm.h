#ifndef TEST_AT32F403A_407_CRM_H
#define TEST_AT32F403A_407_CRM_H

#include "at32f403a_407.h"

typedef enum
{
    CRM_GPIOA_PERIPH_CLOCK = 0,
    CRM_GPIOB_PERIPH_CLOCK,
    CRM_GPIOC_PERIPH_CLOCK,
    CRM_GPIOE_PERIPH_CLOCK,
    CRM_IOMUX_PERIPH_CLOCK,
    CRM_I2C1_PERIPH_CLOCK,
    CRM_I2C3_PERIPH_CLOCK,
    CRM_UART7_PERIPH_CLOCK
} crm_periph_clock_type;

void crm_periph_clock_enable(crm_periph_clock_type crm_periph_clock, confirm_state new_state);

#endif
