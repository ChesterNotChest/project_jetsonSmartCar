/*
 * Course task 16 motor driver, adapted to the real course package.
 *
 * Pin/channel mapping verified against the working iCar.bin firmware
 * (2026-12-22, see exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md and
 * openspec/changes/complete-task4-motor-encoder):
 *   M1 / iCar id0 = TMR4 CH4/CH3 (PD15/PD14)  -> requires TMR4_MUX
 *   M2 / iCar id1 = TMR9 CH1/CH2 (PE5/PE6)    -> requires TMR9_MUX
 *   M3 / iCar id2 = TMR2 CH2/CH1 (PA1/PA0)    -> default mapping, no TMR2_MUX
 *   M4 / iCar id3 = TMR1 CH2C/CH1 (PE10/PE9)  -> requires TMR1_MUX_11 + TMR1 OEN
 *
 * PB10/PB11 are NOT motor PWM inputs on this board: iCar.bin drives them as
 * ordinary GPIO and they flash the headlights.  The old schematic-derived
 * M2=TMR2_CH3/CH4 PB10/PB11 mapping is therefore removed.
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

/* CCTRL channel-enable bits (offset +0x20).  TMR1 is an advanced timer and
 * also needs the main-output OEN bit (BRK bit 15); TMR2/4/9 are
 * general-purpose timers and have no OEN gate. */
#define MOTOR_CCTRL_C1EN  (1UL << 0)
#define MOTOR_CCTRL_C2EN  (1UL << 4)
#define MOTOR_CCTRL_C2CEN (1UL << 6)
#define MOTOR_CCTRL_C3EN  (1UL << 8)
#define MOTOR_CCTRL_C4EN  (1UL << 12)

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
    {MOTOR_ID_M1, TMR4, TMR_SELECT_CHANNEL_4, TMR_SELECT_CHANNEL_3,
     GPIOD, GPIO_PINS_15, 15, GPIOD, GPIO_PINS_14, 14, 4, 3, "M1"},
    {MOTOR_ID_M2, TMR9, TMR_SELECT_CHANNEL_1, TMR_SELECT_CHANNEL_2,
     GPIOE, GPIO_PINS_5, 5, GPIOE, GPIO_PINS_6, 6, 1, 2, "M2"},
    {MOTOR_ID_M3, TMR2, TMR_SELECT_CHANNEL_2, TMR_SELECT_CHANNEL_1,
     GPIOA, GPIO_PINS_1, 1, GPIOA, GPIO_PINS_0, 0, 2, 1, "M3"},
    {MOTOR_ID_M4, TMR1, TMR_SELECT_CHANNEL_2, TMR_SELECT_CHANNEL_1,
     GPIOE, GPIO_PINS_10, 10, GPIOE, GPIO_PINS_9, 9, 2, 1, "M4"},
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

    /* iCar uses PE9/PE10 (TMR1), PD14/PD15 (TMR4), PE5/PE6 (TMR9) and the
     * default PA0/PA1 (TMR2) pins.  TMR2_MUX_10 is deliberately not enabled. */
    gpio_pin_remap_config(TMR1_MUX_11, TRUE);
    gpio_pin_remap_config(TMR4_MUX, TRUE);
    gpio_pin_remap_config(TMR9_MUX, TRUE);
}

static void motor_tmr_init(void)
{
    tmr_output_config_type output;
    tmr_output_config_type output_ch2c;

    tmr_base_init(TMR1, MOTOR_PWM_PERIOD - 1, 2 - 1);
    tmr_base_init(TMR2, MOTOR_PWM_PERIOD - 1, 2 - 1);
    tmr_base_init(TMR4, MOTOR_PWM_PERIOD - 1, 2 - 1);
    tmr_base_init(TMR9, MOTOR_PWM_PERIOD - 1, 2 - 1);
    tmr_cnt_dir_set(TMR1, TMR_COUNT_UP);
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

    tmr_output_channel_config(TMR1, TMR_SELECT_CHANNEL_1, &output);
    tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_1, &output);
    tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_2, &output);
    tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_3, &output);
    tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_4, &output);
    tmr_output_channel_config(TMR9, TMR_SELECT_CHANNEL_1, &output);
    tmr_output_channel_config(TMR9, TMR_SELECT_CHANNEL_2, &output);

    /* TMR1 channel 2 is used as its complementary output CH2C on PE10.
     * Clear C2EN (bit 4) and enable C2CEN (bit 6) so TMR1 CCTRL is
     * C1EN | C2CEN = 0x41, matching the working iCar.bin configuration. */
    tmr_output_default_para_init(&output_ch2c);
    output_ch2c.oc_mode = TMR_OUTPUT_CONTROL_PWM_MODE_B;
    output_ch2c.oc_output_state = FALSE;
    output_ch2c.oc_polarity = TMR_OUTPUT_ACTIVE_LOW;
    output_ch2c.oc_idle_state = FALSE;
    output_ch2c.occ_output_state = TRUE;
    output_ch2c.occ_polarity = TMR_OUTPUT_ACTIVE_LOW;
    output_ch2c.occ_idle_state = FALSE;
    tmr_output_channel_config(TMR1, TMR_SELECT_CHANNEL_2, &output_ch2c);

    /* Make sure every channel is low before the outputs are enabled. */
    tmr_channel_value_set(TMR1, TMR_SELECT_CHANNEL_1, 0);
    tmr_channel_value_set(TMR1, TMR_SELECT_CHANNEL_2, 0);
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_1, 0);
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_2, 0);
    tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_3, 0);
    tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_4, 0);
    tmr_channel_value_set(TMR9, TMR_SELECT_CHANNEL_1, 0);
    tmr_channel_value_set(TMR9, TMR_SELECT_CHANNEL_2, 0);

    /* Only TMR1 is an advanced timer with a main-output OEN gate.
     * TMR2/4/9 must not call tmr_output_enable(). */
    tmr_output_enable(TMR1, TRUE);
    tmr_counter_enable(TMR1, TRUE);
    tmr_counter_enable(TMR2, TRUE);
    tmr_counter_enable(TMR4, TRUE);
    tmr_counter_enable(TMR9, TRUE);
}

static int motor_verify_timer(tmr_type *tmr, const char *name,
                              uint32_t channel_mask, uint8_t require_oen)
{
    uint32_t cctrl = tmr->cctrl;
    uint8_t oen_ok = 1U;

    if (require_oen != 0U && tmr->brk_bit.oen != 1) {
        oen_ok = 0U;
    }
    if (tmr->pr != (MOTOR_PWM_PERIOD - 1) || tmr->div != 1 ||
        tmr->ctrl1_bit.tmren != 1 ||
        (cctrl & channel_mask) != channel_mask || oen_ok == 0U) {
        printf("[MOTOR] verify %s NG: pr=%lu div=%lu tmren=%lu "
               "cctrl=0x%lx want=0x%lx oen=%u\n",
               name, (unsigned long)tmr->pr, (unsigned long)tmr->div,
               (unsigned long)tmr->ctrl1_bit.tmren,
               (unsigned long)cctrl, (unsigned long)channel_mask,
               (unsigned)oen_ok);
        return -1;
    }
    return 0;
}

int motor_init(void)
{
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOD_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR1_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR2_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR4_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_TMR9_PERIPH_CLOCK, TRUE);

    motor_gpio_init();
    motor_tmr_init();
    Motor_Stop(0);

    g_motor_ready = 0;
    if (motor_verify_timer(TMR1, "TMR1",
                           MOTOR_CCTRL_C1EN | MOTOR_CCTRL_C2CEN, 1U) != 0 ||
        motor_verify_timer(TMR2, "TMR2",
                           MOTOR_CCTRL_C1EN | MOTOR_CCTRL_C2EN, 0U) != 0 ||
        motor_verify_timer(TMR4, "TMR4",
                           MOTOR_CCTRL_C3EN | MOTOR_CCTRL_C4EN, 0U) != 0 ||
        motor_verify_timer(TMR9, "TMR9",
                           MOTOR_CCTRL_C1EN | MOTOR_CCTRL_C2EN, 0U) != 0) {
        return -1;
    }
    g_motor_ready = 1;
    printf("[MOTOR] init OK (iCar channel mapping, compile-verified only)\n");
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
    printf("[MOTOR] TMR1/2/4/9: pr=%lu div=%lu -> %lu Hz "
           "(assumes TMRCLK=APB1; if TMRCLK=2xAPB1 then %lu Hz)\n",
           (unsigned long)TMR2->pr, (unsigned long)TMR2->div,
           (unsigned long)hz, (unsigned long)(hz * 2));
    printf("[MOTOR] nominal 120MHz/2/4000=%u Hz\n", MOTOR_PWM_NOMINAL_HZ);

    for (i = 0; i < MAX_MOTOR; i++) {
        const Motor_Map *map = &g_motor_map[i];
        const char *tmr_name = (map->tmr == TMR1) ? "TMR1" :
                               (map->tmr == TMR2) ? "TMR2" :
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
    printf("[MOTOR] iCar mapping: id0=TMR4 PD15/PD14, id1=TMR9 PE5/PE6, "
           "id2=TMR2 PA1/PA0, id3=TMR1 CH2C/CH1 PE10/PE9; PB10/PB11=not motor\n");
    printf("[MOTOR] stop: brake=0 -> both low (coast), brake=1 -> both high (brake)\n");
    printf("[MOTOR] command->pulse: 0->0, 1->%d, 2000->%d, 4000->%d (tentative)\n",
           Motor_Command_To_Pulse(1), Motor_Command_To_Pulse(2000),
           Motor_Command_To_Pulse(4000));
}
