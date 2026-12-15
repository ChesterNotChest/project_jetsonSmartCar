#ifndef AT32F403A_407_CRM_STUB_H
#define AT32F403A_407_CRM_STUB_H

#include "at32f403a_407.h"

typedef uint32_t crm_periph_clock_type;

#define CRM_IOMUX_PERIPH_CLOCK  (1UL << 0)
#define CRM_GPIOA_PERIPH_CLOCK  (1UL << 1)
#define CRM_GPIOB_PERIPH_CLOCK  (1UL << 2)
#define CRM_GPIOC_PERIPH_CLOCK  (1UL << 3)
#define CRM_GPIOD_PERIPH_CLOCK  (1UL << 4)
#define CRM_GPIOE_PERIPH_CLOCK  (1UL << 5)
#define CRM_USART1_PERIPH_CLOCK (1UL << 6)

#define CRM_NRST_RESET_FLAG     (1UL << 26)
#define CRM_POR_RESET_FLAG      (1UL << 27)
#define CRM_SW_RESET_FLAG       (1UL << 28)
#define CRM_WDT_RESET_FLAG      (1UL << 29)
#define CRM_WWDT_RESET_FLAG     (1UL << 30)
#define CRM_LOWPOWER_RESET_FLAG (1UL << 31)

void crm_periph_clock_enable(crm_periph_clock_type value, confirm_state new_state);
#define CRM_ALL_RESET_FLAG (CRM_POR_RESET_FLAG | CRM_NRST_RESET_FLAG | CRM_SW_RESET_FLAG | CRM_WDT_RESET_FLAG | CRM_WWDT_RESET_FLAG | CRM_LOWPOWER_RESET_FLAG)
flag_status crm_flag_get(uint32_t flag);
void crm_flag_clear(uint32_t flag);

#endif
