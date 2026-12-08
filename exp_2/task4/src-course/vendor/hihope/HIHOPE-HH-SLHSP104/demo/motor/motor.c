/*
 * Course task 16 motor driver, adapted to the real course package.
 *
 * Schematic-derived mapping (see motor.h):
 *   M1 = TMR2 CH1/CH2 (PA0/PA1)
 *   M2 = TMR2 CH3/CH4 (PB10/PB11)   -> requires TMR2_MUX_10
 *   M3 = TMR4 CH3/CH4 (PD14/PD15)   -> requires TMR4_MUX
 *   M4 = TMR9 CH1/CH2 (PE5/PE6)     -> requires TMR9_MUX
 *
 * PWM mode B + active-low polarity is used exactly like the tutorial:
 *   CCR = 0    -> pin low  for the whole period
 *   CCR = x    -> pin high for x counts, low for the rest
 *   CCR = 4000 -> pin high for the whole period
 * This makes "one channel = pulse, the other = 0" match the AM2857
 * IN_A/IN_B truth table.
 */
#include "motor.h"

#include <stdio.h>

typedef struct {
    uint8_t id;
    tmr_type *tmr;
    tmr_channel_select_type in_a;
    tmr_channel_select_type in_b;
    gpio_type *port_a;
    uint16_t pin_a;
    uint8_t pin_a_num;
    gpio_type *port_b;
    uint16_t pin_b;
    uint8_t pin_b_num;
    uint8_t ch_a_num;
    uint8_t ch_b_num;
    const char *name;
} Motor_Map;

static const Motor_Map g_motor_map[MAX_MOTOR] = {
    {MOTOR_ID_M1, TMR2, TMR_SELECT_CHANNEL_1, TMR_SELECT_CHANNEL_2,
     GPIOA, GPIO_PINS_0, 0, GPIOA, GPIO_PINS_1, 1, 1, 2, "M1"},
    {MOTOR_ID_M2, TMR2, TMR_SELECT_CHANNEL_3, TMR_SELECT_CHANNEL_4,
     GPIOB, GPIO_PINS_10, 10, GPIOB, GPIO_PINS_11, 11, 3, 4, "M2"},
    {MOTOR_ID_M3, TMR4, TMR_SELECT_CHANNEL_3, TMR_SELECT_CHANNEL_4,
     GPIOD, GPIO_PINS_14, 14, GPIOD, GPIO_PINS_15, 15, 3, 4, "M3"},
    {MOTOR_ID_M4, TMR9, TMR_SELECT_CHANNEL_1, TMR_SELECT_CHANNEL_2,
     GPIOE, GPIO_PINS_5, 5, GPIOE, GPIO_PINS_6, 6, 1, 2, "M4"},
};

static uint8_t g_motor_ready;

static void motor_apply_pulse(uint8_t motor_id, int16_t pulse)
{
    const Motor_Map *map;
    uint16_t active_pulse;

    if (motor_id >= MAX_MOTOR) {
        return;
    }
    map = &g_motor_map[motor_id];

    /* Go through zero first so a sign change can never leave both inputs
     * asserted at the same time.  The brief coast is intentional. */
    tmr_channel_value_set(map->tmr, map->in_a, 0);
    tmr_channel_value_set(map->tmr, map->in_b, 0);

    if (pulse > 0) {
        active_pulse = (uint16_t)pulse;
        tmr_channel_value_set(map->tmr, map->in_a, active_pulse);
    } else if (pulse < 0) {
        active_pulse = (uint16_t)(-pulse);
        tmr_channel_value_set(map->tmr, map->in_b, active_pulse);
    }
}

int16_t Motor_Command_To_Pulse(int16_t command)
{
    int32_t pulse = command;

    if (pulse > 0) {
        pulse += MOTOR_DEAD_ZONE_PULSE;
    } else if (pulse < 0) {
        pulse -= MOTOR_DEAD_ZONE_PULSE;
    }
    if (pulse > MOTOR_MAX_PULSE) {
        pulse = MOTOR_MAX_PULSE;
    } else if (pulse < -MOTOR_MAX_PULSE) {
        pulse = -MOTOR_MAX_PULSE;
    }
    return (int16_t)pulse;
}

void Motor_Set_Pwm(uint8_t motor_id, int16_t command)
{
    if (!g_motor_ready || motor_id >= MAX_MOTOR) {
        return;
    }
    motor_apply_pulse(motor_id, Motor_Command_To_Pulse(command));
}

void Motor_Set_Pulse(uint8_t motor_id, int16_t pulse)
{
    if (!g_motor_ready || motor_id >= MAX_MOTOR) {
        return;
    }
    if (pulse > MOTOR_MAX_PULSE) {
        pulse = MOTOR_MAX_PULSE;
    } else if (pulse < -MOTOR_MAX_PULSE) {
        pulse = -MOTOR_MAX_PULSE;
    }
    motor_apply_pulse(motor_id, pulse);
}

void Motor_Stop(uint8_t brake)
{
    uint16_t pulse = (brake != 0) ? MOTOR_MAX_PULSE : 0;
    uint8_t i;

    for (i = 0; i < MAX_MOTOR; i++) {
        const Motor_Map *map = &g_motor_map[i];
        tmr_channel_value_set(map->tmr, map->in_a, pulse);
        tmr_channel_value_set(map->tmr, map->in_b, pulse);
    }
}

static void motor_gpio_init(void)
{
    gpio_init_type gpio;
    uint8_t i;

    gpio_default_para_init(&gpio);
    gpio.gpio_mode = GPIO_MODE_MUX;
    gpio.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio.gpio_pull = GPIO_PULL_NONE;
    gpio.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;

    for (i = 0; i < MAX_MOTOR; i++) {
        const Motor_Map *map = &g_motor_map[i];
        gpio.gpio_pins = map->pin_a;
        gpio_init(map->port_a, &gpio);
        gpio.gpio_pins = map->pin_b;
        gpio_init(map->port_b, &gpio);
    }

    /* M2 uses TMR2_CH3/CH4 on PB10/PB11; this remap is required.  The
     * tutorial motor snippet omitted it, while the encoder snippet had it. */
    gpio_pin_remap_config(TMR2_MUX_10, TRUE);
    gpio_pin_remap_config(TMR4_MUX, TRUE);
    gpio_pin_remap_config(TMR9_MUX, TRUE);
}

static void motor_tmr_init(void)
{
    tmr_output_config_type output;

    tmr_base_init(TMR2, MOTOR_PWM_PERIOD - 1, 2 - 1);
    tmr_base_init(TMR4, MOTOR_PWM_PERIOD - 1, 2 - 1);
    tmr_base_init(TMR9, MOTOR_PWM_PERIOD - 1, 2 - 1);
    tmr_cnt_dir_set(TMR2, TMR_COUNT_UP);
    tmr_cnt_dir_set(TMR4, TMR_COUNT_UP);
    tmr_cnt_dir_set(TMR9, TMR_COUNT_UP);

    tmr_output_default_para_init(&output);
    output.oc_mode = TMR_OUTPUT_CONTROL_PWM_MODE_B;
    output.oc_output_state = TRUE;
    output.oc_polarity = TMR_OUTPUT_ACTIVE_LOW;
    output.oc_idle_state = FALSE; /* low while disabled: coast, not brake */
    output.occ_output_state = FALSE;
    output.occ_polarity = TMR_OUTPUT_ACTIVE_LOW;
    output.occ_idle_state = FALSE;

    tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_1, &output);
    tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_2, &output);
    tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_3, &output);
    tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_4, &output);
    tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_3, &output);
    tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_4, &output);
    tmr_output_channel_config(TMR9, TMR_SELECT_CHANNEL_1, &output);
    tmr_output_channel_config(TMR9, TMR_SELECT_CHANNEL_2, &output);

    /* Make sure every channel is low before the outputs are enabled. */
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_1, 0);
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_2, 0);
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_3, 0);
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_4, 0);
    tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_3, 0);
    tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_4, 0);
    tmr_channel_value_set(TMR9, TMR_SELECT_CHANNEL_1, 0);
    tmr_channel_value_set(TMR9, TMR_SELECT_CHANNEL_2, 0);

    tmr_output_enable(TMR2, TRUE);
    tmr_output_enable(TMR4, TRUE);
    tmr_output_enable(TMR9, TRUE);
    tmr_counter_enable(TMR2, TRUE);
    tmr_counter_enable(TMR4, TRUE);
    tmr_counter_enable(TMR9, TRUE);
}

static int motor_verify_timer(tmr_type *tmr, const char *name)
{
    if (tmr->pr != (MOTOR_PWM_PERIOD - 1) || tmr->div != 1 ||
        tmr->ctrl1_bit.tmren != 1 || tmr->brk_bit.oen != 1) {
        printf("[MOTOR] verify %s NG: pr=%lu div=%lu tmren=%lu oen=%lu\n",
               name, (unsigned long)tmr->pr, (unsigned long)tmr->div,
               (unsigned long)tmr->ctrl1_bit.tmren,
               (unsigned long)tmr->brk_bit.oen);
        return -1;
    }
    return 0;
}

int motor_init(void)
{
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOD_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR2_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR4_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR9_PERIPH_CLOCK, TRUE);

    motor_gpio_init();
    motor_tmr_init();
    Motor_Stop(0);

    g_motor_ready = 0;
    if (motor_verify_timer(TMR2, "TMR2") != 0 ||
        motor_verify_timer(TMR4, "TMR4") != 0 ||
        motor_verify_timer(TMR9, "TMR9") != 0) {
        return -1;
    }
    g_motor_ready = 1;
    printf("[MOTOR] init OK (schematic mapping, compile-verified only)\n");
    return 0;
}

void Motor_Log_Config(void)
{
    crm_clocks_freq_type clocks;
    uint32_t tmrclk;
    uint32_t hz;
    uint8_t i;

    crm_clocks_freq_get(&clocks);
    tmrclk = clocks.apb1_freq;
    hz = tmrclk / ((uint32_t)(TMR2->pr + 1) * (uint32_t)(TMR2->div + 1));

    printf("[MOTOR] clocks: sclk=%lu ahb=%lu apb1=%lu apb2=%lu\n",
           (unsigned long)clocks.sclk_freq, (unsigned long)clocks.ahb_freq,
           (unsigned long)clocks.apb1_freq, (unsigned long)clocks.apb2_freq);
    printf("[MOTOR] TMR2/4/9: pr=%lu div=%lu -> %lu Hz "
           "(assumes TMRCLK=APB1; if TMRCLK=2xAPB1 then %lu Hz)\n",
           (unsigned long)TMR2->pr, (unsigned long)TMR2->div,
           (unsigned long)hz, (unsigned long)(hz * 2));
    printf("[MOTOR] nominal 120MHz/2/4000=%u Hz\n", MOTOR_PWM_NOMINAL_HZ);

    for (i = 0; i < MAX_MOTOR; i++) {
        const Motor_Map *map = &g_motor_map[i];
        const char *tmr_name = (map->tmr == TMR2) ? "TMR2" :
                               (map->tmr == TMR4) ? "TMR4" : "TMR9";
        const char *port_a_name = (map->port_a == GPIOA) ? "PA" :
                                  (map->port_a == GPIOB) ? "PB" :
                                  (map->port_a == GPIOD) ? "PD" : "PE";
        const char *port_b_name = (map->port_b == GPIOA) ? "PA" :
                                  (map->port_b == GPIOB) ? "PB" :
                                  (map->port_b == GPIOD) ? "PD" : "PE";

        printf("[MOTOR] %s: %s%u/%s%u -> %s CH%u/CH%u\n",
               map->name, port_a_name, (unsigned)map->pin_a_num,
               port_b_name, (unsigned)map->pin_b_num, tmr_name,
               (unsigned)map->ch_a_num, (unsigned)map->ch_b_num);
    }
    printf("[MOTOR] stop: brake=0 -> both low (coast), brake=1 -> both high (brake)\n");
    printf("[MOTOR] command->pulse: 0->0, 1->%d, 2000->%d, 4000->%d (tentative)\n",
           Motor_Command_To_Pulse(1), Motor_Command_To_Pulse(2000),
           Motor_Command_To_Pulse(4000));
}
