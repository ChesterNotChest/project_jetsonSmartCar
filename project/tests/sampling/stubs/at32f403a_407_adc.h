#ifndef SAMPLING_STUB_AT32F403A_407_ADC_H
#define SAMPLING_STUB_AT32F403A_407_ADC_H

#include "at32f403a_407.h"

typedef struct {
    uint32_t tag;
} adc_type;

#define ADC2 ((adc_type *)0x40012400UL)

#define ADC_CCE_FLAG ((uint8_t)0x02)

typedef enum {
    ADC_INDEPENDENT_MODE = 0x00,
} adc_combine_mode_type;

typedef enum {
    ADC_RIGHT_ALIGNMENT = 0x00,
    ADC_LEFT_ALIGNMENT = 0x01,
} adc_data_align_type;

typedef enum {
    ADC_CHANNEL_0 = 0x00,
    ADC_CHANNEL_1 = 0x01,
    ADC_CHANNEL_2 = 0x02,
    ADC_CHANNEL_3 = 0x03,
    ADC_CHANNEL_4 = 0x04,
    ADC_CHANNEL_5 = 0x05,
    ADC_CHANNEL_6 = 0x06,
    ADC_CHANNEL_7 = 0x07,
    ADC_CHANNEL_8 = 0x08,
} adc_channel_select_type;

typedef enum {
    ADC_SAMPLETIME_1_5 = 0x00,
    ADC_SAMPLETIME_7_5 = 0x01,
    ADC_SAMPLETIME_13_5 = 0x02,
    ADC_SAMPLETIME_28_5 = 0x03,
    ADC_SAMPLETIME_41_5 = 0x04,
    ADC_SAMPLETIME_55_5 = 0x05,
    ADC_SAMPLETIME_71_5 = 0x06,
    ADC_SAMPLETIME_239_5 = 0x07,
} adc_sampletime_select_type;

typedef enum {
    ADC12_ORDINARY_TRIG_SOFTWARE = 0x07,
} adc_ordinary_trig_select_type;

typedef struct {
    confirm_state sequence_mode;
    confirm_state repeat_mode;
    adc_data_align_type data_align;
    uint8_t ordinary_channel_length;
} adc_base_config_type;

void adc_combine_mode_select(adc_combine_mode_type combine_mode);
void adc_base_default_para_init(adc_base_config_type *adc_base_struct);
void adc_base_config(adc_type *adc_x, adc_base_config_type *adc_base_struct);
void adc_enable(adc_type *adc_x, confirm_state new_state);
void adc_calibration_init(adc_type *adc_x);
flag_status adc_calibration_init_status_get(adc_type *adc_x);
void adc_calibration_start(adc_type *adc_x);
flag_status adc_calibration_status_get(adc_type *adc_x);
void adc_ordinary_channel_set(adc_type *adc_x,
                              adc_channel_select_type adc_channel,
                              uint8_t adc_sequence,
                              adc_sampletime_select_type adc_sampletime);
void adc_ordinary_conversion_trigger_set(
    adc_type *adc_x, adc_ordinary_trig_select_type adc_ordinary_trig,
    confirm_state new_state);
void adc_ordinary_software_trigger_enable(adc_type *adc_x,
                                          confirm_state new_state);
uint16_t adc_ordinary_conversion_data_get(adc_type *adc_x);
flag_status adc_flag_get(adc_type *adc_x, uint8_t adc_flag);
void adc_flag_clear(adc_type *adc_x, uint32_t adc_flag);

#endif
