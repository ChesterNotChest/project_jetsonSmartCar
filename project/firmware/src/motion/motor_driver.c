/*
 * route_car motor driver for iCar id0..id3 PWM channels:
 *   M1 TMR4 CH3/CH4 PD14/PD15
 *   M2 TMR9 CH1/CH2 PE5/PE6
 *   M3 TMR2 CH1/CH2 PA0/PA1 (default TMR2 mapping)
 *   M4 TMR1 CH1 + CH2C complementary PE9/PE10
 * Initialization verifies CCTRL channel-enable/polarity bits, PR, DIV, TMREN
 * and the advanced-timer TMR1 main-output OEN bit.
 */
#include "motor_driver.h"

#include "at32f403a_407.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_tmr.h"

typedef struct {
    tmr_type *tmr;
    tmr_channel_select_type in_a;
    /* CCR channel written for input B. For TMR1 this is channel 2 (C2DT);
     * PE10 is the CH2C complementary output enabled through CCTRL.C2CEN. */
    tmr_channel_select_type in_b;
    gpio_type *port_a;
    gpio_type *port_b;
    uint16_t pin_a;
    uint16_t pin_b;
} motor_hw_map_t;

/* Physical M1..M4 mapping in iCar id0..id3 order. */
static const motor_hw_map_t s_motor_hw[MOTOR_DRIVER_CHANNEL_COUNT] = {
    {TMR4, TMR_SELECT_CHANNEL_3, TMR_SELECT_CHANNEL_4,
     GPIOD, GPIOD, GPIO_PINS_14, GPIO_PINS_15},
    {TMR9, TMR_SELECT_CHANNEL_1, TMR_SELECT_CHANNEL_2,
     GPIOE, GPIOE, GPIO_PINS_5, GPIO_PINS_6},
    {TMR2, TMR_SELECT_CHANNEL_1, TMR_SELECT_CHANNEL_2,
     GPIOA, GPIOA, GPIO_PINS_0, GPIO_PINS_1},
    {TMR1, TMR_SELECT_CHANNEL_1, TMR_SELECT_CHANNEL_2,
     GPIOE, GPIOE, GPIO_PINS_9, GPIO_PINS_10},
};

static bool s_motor_ready;

static void motor_write_channel_pair(const motor_hw_map_t *map,
                                     uint16_t pulse_a, uint16_t pulse_b)
{
    tmr_channel_value_set(map->tmr, map->in_a, pulse_a);
    tmr_channel_value_set(map->tmr, map->in_b, pulse_b);
}

static void motor_gpio_init(void)
{
    gpio_init_type gpio;
    uint32_t i;

    gpio_default_para_init(&gpio);
    gpio.gpio_mode = GPIO_MODE_MUX;
    gpio.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio.gpio_pull = GPIO_PULL_NONE;
    gpio.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;

    for (i = 0U; i < MOTOR_DRIVER_CHANNEL_COUNT; i++) {
        const motor_hw_map_t *map = &s_motor_hw[i];
        gpio.gpio_pins = map->pin_a;
        gpio_init(map->port_a, &gpio);
        gpio.gpio_pins = map->pin_b;
        gpio_init(map->port_b, &gpio);
    }

    /* TMR1 CH1/CH2C need MUX_11 for PE9/PE10. TMR2 stays on its default
     * PA0/PA1 mapping; the legacy remap to the other port is not enabled. */
    gpio_pin_remap_config(TMR1_MUX_11, TRUE);
    gpio_pin_remap_config(TMR4_MUX, TRUE);
    gpio_pin_remap_config(TMR9_MUX, TRUE);
}

static void motor_tmr_init(void)
{
    tmr_output_config_type output;
    tmr_output_config_type comp_output;

    tmr_base_init(TMR1, MOTOR_DRIVER_PWM_PERIOD - 1U, 1U);
    tmr_base_init(TMR2, MOTOR_DRIVER_PWM_PERIOD - 1U, 1U);
    tmr_base_init(TMR4, MOTOR_DRIVER_PWM_PERIOD - 1U, 1U);
    tmr_base_init(TMR9, MOTOR_DRIVER_PWM_PERIOD - 1U, 1U);
    tmr_cnt_dir_set(TMR1, TMR_COUNT_UP);
    tmr_cnt_dir_set(TMR2, TMR_COUNT_UP);
    tmr_cnt_dir_set(TMR4, TMR_COUNT_UP);
    tmr_cnt_dir_set(TMR9, TMR_COUNT_UP);

    tmr_output_default_para_init(&output);
    output.oc_mode = TMR_OUTPUT_CONTROL_PWM_MODE_B;
    output.oc_output_state = TRUE;
    output.oc_polarity = TMR_OUTPUT_ACTIVE_LOW;
    output.oc_idle_state = FALSE;
    output.occ_output_state = FALSE;
    output.occ_polarity = TMR_OUTPUT_ACTIVE_LOW;
    output.occ_idle_state = FALSE;

    tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_3, &output);
    tmr_output_channel_config(TMR4, TMR_SELECT_CHANNEL_4, &output);
    tmr_output_channel_config(TMR9, TMR_SELECT_CHANNEL_1, &output);
    tmr_output_channel_config(TMR9, TMR_SELECT_CHANNEL_2, &output);
    tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_1, &output);
    tmr_output_channel_config(TMR2, TMR_SELECT_CHANNEL_2, &output);
    tmr_output_channel_config(TMR1, TMR_SELECT_CHANNEL_1, &output);

    /* TMR1 CH2C (PE10) is the complementary output of channel 2; the SDK
     * channel config API takes channel 2 and enables CH2C via CCTRL.C2CEN. */
    tmr_output_default_para_init(&comp_output);
    comp_output.oc_mode = TMR_OUTPUT_CONTROL_PWM_MODE_B;
    comp_output.oc_output_state = FALSE;
    comp_output.oc_polarity = TMR_OUTPUT_ACTIVE_LOW;
    comp_output.oc_idle_state = FALSE;
    comp_output.occ_output_state = TRUE;
    comp_output.occ_polarity = TMR_OUTPUT_ACTIVE_LOW;
    comp_output.occ_idle_state = FALSE;
    tmr_output_channel_config(TMR1, TMR_SELECT_CHANNEL_2, &comp_output);

    /* Keep every bridge input low while the counters start. */
    tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_3, 0U);
    tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_4, 0U);
    tmr_channel_value_set(TMR9, TMR_SELECT_CHANNEL_1, 0U);
    tmr_channel_value_set(TMR9, TMR_SELECT_CHANNEL_2, 0U);
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_1, 0U);
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_2, 0U);
    tmr_channel_value_set(TMR1, TMR_SELECT_CHANNEL_1, 0U);
    tmr_channel_value_set(TMR1, TMR_SELECT_CHANNEL_2, 0U);

    /* Advanced timer TMR1 requires main output enable (BRK.OEN). Never call
     * tmr_output_enable() for general-purpose TMR2/TMR4/TMR9. */
    tmr_output_enable(TMR1, TRUE);

    tmr_counter_enable(TMR1, TRUE);
    tmr_counter_enable(TMR2, TRUE);
    tmr_counter_enable(TMR4, TRUE);
    tmr_counter_enable(TMR9, TRUE);
}

static bool motor_verify_timer(tmr_type *tmr, uint32_t cctrl_mask,
                               bool require_oen)
{
    if (tmr->pr != (MOTOR_DRIVER_PWM_PERIOD - 1U) || tmr->div != 1U ||
        tmr->ctrl1_bit.tmren != 1U) {
        return false;
    }
    if ((tmr->cctrl & cctrl_mask) != cctrl_mask) {
        return false;
    }
    if (require_oen && tmr->brk_bit.oen != 1U) {
        return false;
    }
    return true;
}

int motor_driver_init(void)
{
    s_motor_ready = false;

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
    motor_driver_stop(false);

    if (!motor_verify_timer(TMR4, MOTOR_DRIVER_CCTRL_TMR4, false) ||
        !motor_verify_timer(TMR9, MOTOR_DRIVER_CCTRL_TMR9, false) ||
        !motor_verify_timer(TMR2, MOTOR_DRIVER_CCTRL_TMR2, false) ||
        !motor_verify_timer(TMR1, MOTOR_DRIVER_CCTRL_TMR1, true)) {
        motor_driver_stop(false);
        s_motor_ready = false;
        return -1;
    }

    s_motor_ready = true;
    return 0;
}

bool motor_driver_ready(void)
{
    return s_motor_ready;
}

void motor_driver_set_pulse(uint8_t motor_channel, int32_t pulse)
{
    const motor_hw_map_t *map;
    int32_t clamped;

    if (!s_motor_ready || motor_channel >= MOTOR_DRIVER_CHANNEL_COUNT) {
        return;
    }
    map = &s_motor_hw[motor_channel];
    clamped = pulse;
    if (clamped > (int32_t)MOTOR_DRIVER_PWM_MAX) {
        clamped = (int32_t)MOTOR_DRIVER_PWM_MAX;
    } else if (clamped < -((int32_t)MOTOR_DRIVER_PWM_MAX)) {
        clamped = -((int32_t)MOTOR_DRIVER_PWM_MAX);
    }

    /* Pass through both-low before driving the active half-bridge input. */
    motor_write_channel_pair(map, 0U, 0U);
    if (clamped > 0) {
        motor_write_channel_pair(map, (uint16_t)clamped, 0U);
    } else if (clamped < 0) {
        motor_write_channel_pair(map, 0U, (uint16_t)(-clamped));
    }
}

void motor_driver_stop(bool brake)
{
    uint8_t i;
    uint16_t pulse = brake ? (uint16_t)MOTOR_DRIVER_PWM_MAX : 0U;

    for (i = 0U; i < MOTOR_DRIVER_CHANNEL_COUNT; i++) {
        const motor_hw_map_t *map = &s_motor_hw[i];
        motor_write_channel_pair(map, pulse, pulse);
    }
}
