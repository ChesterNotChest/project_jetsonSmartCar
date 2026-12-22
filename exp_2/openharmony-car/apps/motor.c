#include "motor.h"

static void motor_crm_configuration(void)
{
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR1_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR2_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR4_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR9_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOD_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, TRUE);
}

static void motor_gpio_configuration(void)
{
    gpio_init_type configuration;
    gpio_default_para_init(&configuration);
    configuration.gpio_pins = GPIO_PINS_0 | GPIO_PINS_1;
    configuration.gpio_mode = GPIO_MODE_MUX;
    configuration.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    configuration.gpio_pull = GPIO_PULL_NONE;
    configuration.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio_init(GPIOA, &configuration);
    configuration.gpio_pins = GPIO_PINS_14 | GPIO_PINS_15;
    gpio_init(GPIOD, &configuration);
    configuration.gpio_pins = GPIO_PINS_5 | GPIO_PINS_6 | GPIO_PINS_9 | GPIO_PINS_10;
    gpio_init(GPIOE, &configuration);
    gpio_pin_remap_config(TMR1_MUX_11, TRUE);
    gpio_pin_remap_config(TMR4_MUX, TRUE);
    gpio_pin_remap_config(TMR9_MUX, TRUE);
}

static void motor_tmr_configuration(void)
{
    tmr_output_config_type configuration;
    tmr_type *timers[] = {TMR1, TMR2, TMR4, TMR9};
    for (uint32_t timer_index = 0; timer_index < 4; timer_index++) {
        tmr_base_init(timers[timer_index], MOTOR_MAX_PULSE - 1, 2 - 1);
        tmr_cnt_dir_set(timers[timer_index], TMR_COUNT_UP);
    }
    tmr_output_default_para_init(&configuration);
    configuration.oc_mode = TMR_OUTPUT_CONTROL_PWM_MODE_B;
    configuration.oc_output_state = TRUE;
    configuration.oc_polarity = TMR_OUTPUT_ACTIVE_LOW;
    configuration.oc_idle_state = TRUE;
    configuration.occ_output_state = FALSE;
    configuration.occ_polarity = TMR_OUTPUT_ACTIVE_LOW;
    configuration.occ_idle_state = FALSE;
    tmr_output_channel_config(TMR1, TMR_SELECT_CHANNEL_1, &configuration);
    tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_1, &configuration);
    tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_2, &configuration);
    tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_4, &configuration);
    tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_3, &configuration);
    tmr_output_channel_config(TMR9, TMR_SELECT_CHANNEL_1, &configuration);
    tmr_output_channel_config(TMR9, TMR_SELECT_CHANNEL_2, &configuration);
    configuration.oc_output_state = FALSE;
    configuration.oc_idle_state = FALSE;
    configuration.occ_output_state = TRUE;
    configuration.occ_idle_state = TRUE;
    tmr_output_channel_config(TMR1, TMR_SELECT_CHANNEL_2, &configuration);
    Motor_Stop(0);
    /* Only TMR1 (advanced timer) has a main-output OEN gate. */
    tmr_output_enable(TMR1, TRUE);
    for (uint32_t timer_index = 0; timer_index < 4; timer_index++) {
        tmr_counter_enable(timers[timer_index], TRUE);
    }
}

void motor_init(void)
{
    motor_crm_configuration();
    motor_gpio_configuration();
    motor_tmr_configuration();
}

void Motor_Set_Pwm(uint8_t motor_id, int16_t speed)
{
    tmr_type *timers[] = {TMR4, TMR2, TMR1, TMR9};
    tmr_channel_select_type positive_channels[] = {
        TMR_SELECT_CHANNEL_4, TMR_SELECT_CHANNEL_2,
        TMR_SELECT_CHANNEL_2, TMR_SELECT_CHANNEL_1
    };
    tmr_channel_select_type negative_channels[] = {
        TMR_SELECT_CHANNEL_3, TMR_SELECT_CHANNEL_1,
        TMR_SELECT_CHANNEL_1, TMR_SELECT_CHANNEL_2
    };
    if (motor_id >= MAX_MOTOR) {
        return;
    }
    int32_t pulse = speed;
    if (pulse > 0) {
        pulse += MOTOR_IGNORE_PULSE;
    } else if (pulse < 0) {
        pulse -= MOTOR_IGNORE_PULSE;
    }
    if (pulse > MOTOR_MAX_PULSE) {
        pulse = MOTOR_MAX_PULSE;
    } else if (pulse < -MOTOR_MAX_PULSE) {
        pulse = -MOTOR_MAX_PULSE;
    }
    tmr_channel_value_set(timers[motor_id], positive_channels[motor_id], 0);
    tmr_channel_value_set(timers[motor_id], negative_channels[motor_id], 0);
    tmr_channel_value_set(timers[motor_id],
        pulse >= 0 ? positive_channels[motor_id] : negative_channels[motor_id],
        pulse >= 0 ? pulse : -pulse);
}

void Motor_Stop(uint8_t brake)
{
    uint16_t pulse = brake == 0 ? 0 : MOTOR_MAX_PULSE;
    tmr_channel_value_set(TMR1, TMR_SELECT_CHANNEL_1, pulse);
    tmr_channel_value_set(TMR1, TMR_SELECT_CHANNEL_2, pulse);
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_1, pulse);
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_2, pulse);
    tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_4, pulse);
    tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_3, pulse);
    tmr_channel_value_set(TMR9, TMR_SELECT_CHANNEL_1, pulse);
    tmr_channel_value_set(TMR9, TMR_SELECT_CHANNEL_2, pulse);
}
