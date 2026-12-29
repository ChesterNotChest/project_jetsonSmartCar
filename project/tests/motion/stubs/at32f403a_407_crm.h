#ifndef AT32F403A_407_CRM_MOTION_STUB_H
#define AT32F403A_407_CRM_MOTION_STUB_H

#include "at32f403a_407.h"

typedef uint32_t crm_periph_clock_type;

#define CRM_IOMUX_PERIPH_CLOCK  (1UL << 0)
#define CRM_GPIOA_PERIPH_CLOCK  (1UL << 1)
#define CRM_GPIOB_PERIPH_CLOCK  (1UL << 2)
#define CRM_GPIOC_PERIPH_CLOCK  (1UL << 3)
#define CRM_GPIOD_PERIPH_CLOCK  (1UL << 4)
#define CRM_GPIOE_PERIPH_CLOCK  (1UL << 5)
#define CRM_TMR1_PERIPH_CLOCK   (1UL << 9)
#define CRM_TMR2_PERIPH_CLOCK   (1UL << 10)
#define CRM_TMR4_PERIPH_CLOCK   (1UL << 11)
#define CRM_TMR9_PERIPH_CLOCK   (1UL << 12)

void crm_periph_clock_enable(crm_periph_clock_type value, confirm_state new_state);

#endif
