#ifndef SAMPLING_STUB_AT32F403A_407_CRM_H
#define SAMPLING_STUB_AT32F403A_407_CRM_H

#include "at32f403a_407.h"

typedef uint32_t crm_periph_clock_type;

#define CRM_GPIOA_PERIPH_CLOCK (1UL << 1)
#define CRM_GPIOC_PERIPH_CLOCK (1UL << 3)
#define CRM_ADC2_PERIPH_CLOCK (1UL << 10)
#define CRM_TMR3_PERIPH_CLOCK (1UL << 16)

typedef enum {
    CRM_ADC_DIV_2 = 0x00,
    CRM_ADC_DIV_4 = 0x01,
    CRM_ADC_DIV_6 = 0x02,
    CRM_ADC_DIV_8 = 0x03,
    CRM_ADC_DIV_12 = 0x05,
    CRM_ADC_DIV_16 = 0x07,
} crm_adc_div_type;

typedef struct {
    uint32_t sclk_freq;
    uint32_t ahb_freq;
    uint32_t apb2_freq;
    uint32_t apb1_freq;
    uint32_t adc_freq;
} crm_clocks_freq_type;

void crm_periph_clock_enable(crm_periph_clock_type value,
                             confirm_state new_state);
void crm_adc_clock_div_set(crm_adc_div_type div_value);
void crm_clocks_freq_get(crm_clocks_freq_type *clocks_struct);

#endif
