#include <stdio.h>

#include "motor_driver.h"
#include "motion_stubs.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                         \
        }                                                                     \
    } while (0)

#define LEGACY_TMR2_MUX_10_BIT (1UL << 20)

static int all_channels_low(void)
{
    if (stub_tmr_channel_value(TMR4, TMR_SELECT_CHANNEL_3) != 0U ||
        stub_tmr_channel_value(TMR4, TMR_SELECT_CHANNEL_4) != 0U ||
        stub_tmr_channel_value(TMR9, TMR_SELECT_CHANNEL_1) != 0U ||
        stub_tmr_channel_value(TMR9, TMR_SELECT_CHANNEL_2) != 0U ||
        stub_tmr_channel_value(TMR2, TMR_SELECT_CHANNEL_1) != 0U ||
        stub_tmr_channel_value(TMR2, TMR_SELECT_CHANNEL_2) != 0U ||
        stub_tmr_channel_value(TMR1, TMR_SELECT_CHANNEL_1) != 0U ||
        stub_tmr_channel_value(TMR1, TMR_SELECT_CHANNEL_2) != 0U) {
        return 0;
    }
    return 1;
}

static int test_init_and_masks(void)
{
    uint32_t clocks;
    uint32_t remap;
    stub_motion_reset_all();
    CHECK(motor_driver_init() == 0);
    CHECK(motor_driver_ready());
    clocks = stub_clock_mask();
    CHECK((clocks & CRM_IOMUX_PERIPH_CLOCK) != 0U);
    CHECK((clocks & CRM_GPIOA_PERIPH_CLOCK) != 0U);
    CHECK((clocks & CRM_GPIOB_PERIPH_CLOCK) == 0U);
    CHECK((clocks & CRM_GPIOD_PERIPH_CLOCK) != 0U);
    CHECK((clocks & CRM_GPIOE_PERIPH_CLOCK) != 0U);
    CHECK((clocks & CRM_TMR1_PERIPH_CLOCK) != 0U);
    CHECK((clocks & CRM_TMR2_PERIPH_CLOCK) != 0U);
    CHECK((clocks & CRM_TMR4_PERIPH_CLOCK) != 0U);
    CHECK((clocks & CRM_TMR9_PERIPH_CLOCK) != 0U);
    CHECK(stub_gpio_configured(GPIOD, GPIO_PINS_14));
    CHECK(stub_gpio_configured(GPIOD, GPIO_PINS_15));
    CHECK(stub_gpio_configured(GPIOE, GPIO_PINS_5));
    CHECK(stub_gpio_configured(GPIOE, GPIO_PINS_6));
    CHECK(stub_gpio_configured(GPIOA, GPIO_PINS_0));
    CHECK(stub_gpio_configured(GPIOA, GPIO_PINS_1));
    CHECK(stub_gpio_configured(GPIOE, GPIO_PINS_9));
    CHECK(stub_gpio_configured(GPIOE, GPIO_PINS_10));
    CHECK(!stub_gpio_configured(GPIOB, GPIO_PINS_10));
    CHECK(!stub_gpio_configured(GPIOB, GPIO_PINS_11));
    CHECK(stub_gpio_mode(GPIOD, GPIO_PINS_14) == GPIO_MODE_MUX);
    CHECK(stub_gpio_mode(GPIOE, GPIO_PINS_10) == GPIO_MODE_MUX);
    remap = stub_gpio_remap_mask();
    CHECK((remap & TMR1_MUX_11) != 0U);
    CHECK((remap & TMR4_MUX) != 0U);
    CHECK((remap & TMR9_MUX) != 0U);
    CHECK((remap & LEGACY_TMR2_MUX_10_BIT) == 0U);
    CHECK(remap == (TMR1_MUX_11 | TMR4_MUX | TMR9_MUX));
    CHECK(TMR4->pr == MOTOR_DRIVER_PWM_PERIOD - 1U);
    CHECK(TMR4->div == 1U);
    CHECK(TMR4->ctrl1_bit.tmren == 1U);
    CHECK((TMR4->cctrl & 0x3300U) == 0x3300U);
    CHECK((TMR4->cctrl & MOTOR_DRIVER_CCTRL_TMR4) ==
          MOTOR_DRIVER_CCTRL_TMR4);
    CHECK(TMR9->pr == MOTOR_DRIVER_PWM_PERIOD - 1U);
    CHECK(TMR9->div == 1U);
    CHECK(TMR9->ctrl1_bit.tmren == 1U);
    CHECK((TMR9->cctrl & 0x0033U) == 0x0033U);
    CHECK((TMR9->cctrl & MOTOR_DRIVER_CCTRL_TMR9) ==
          MOTOR_DRIVER_CCTRL_TMR9);
    CHECK(TMR2->pr == MOTOR_DRIVER_PWM_PERIOD - 1U);
    CHECK(TMR2->div == 1U);
    CHECK(TMR2->ctrl1_bit.tmren == 1U);
    CHECK((TMR2->cctrl & 0x0033U) == 0x0033U);
    CHECK((TMR2->cctrl & MOTOR_DRIVER_CCTRL_TMR2) ==
          MOTOR_DRIVER_CCTRL_TMR2);
    CHECK(TMR1->pr == MOTOR_DRIVER_PWM_PERIOD - 1U);
    CHECK(TMR1->div == 1U);
    CHECK(TMR1->ctrl1_bit.tmren == 1U);
    CHECK((TMR1->cctrl & 0x00C3U) == 0x00C3U);
    CHECK((TMR1->cctrl & MOTOR_DRIVER_CCTRL_TMR1) ==
          MOTOR_DRIVER_CCTRL_TMR1);
    /* TMR1 CH2 main output is off; PE10 is driven by CH2C complementary. */
    CHECK((TMR1->cctrl & 0x0010U) == 0U);
    CHECK((TMR1->cctrl & 0x0040U) != 0U);
    CHECK(TMR1->brk_bit.oen == 1U);
    CHECK(TMR2->brk_bit.oen == 0U);
    CHECK(TMR4->brk_bit.oen == 0U);
    CHECK(TMR9->brk_bit.oen == 0U);
    CHECK(stub_tmr_output_enable_calls() == 1U);
    CHECK(all_channels_low());
    return 0;
}

static int test_apply_pulse_and_zero_first(void)
{
    const stub_tmr_write_t *w;
    stub_motion_reset_all();
    CHECK(motor_driver_init() == 0);

    /* M1/id0 = TMR4 CH3/CH4. */
    stub_tmr_clear_writes();
    motor_driver_set_pulse(0U, 1000);
    CHECK(TMR4->ccr[TMR_SELECT_CHANNEL_3] == 1000U);
    CHECK(TMR4->ccr[TMR_SELECT_CHANNEL_4] == 0U);
    CHECK(stub_tmr_write_count() >= 4U);
    w = stub_tmr_write_at(0U);
    CHECK(w != NULL && w->tmr == 1U && w->channel == 4U && w->value == 0U);
    w = stub_tmr_write_at(1U);
    CHECK(w != NULL && w->tmr == 1U && w->channel == 6U && w->value == 0U);
    w = stub_tmr_write_at(2U);
    CHECK(w != NULL && w->tmr == 1U && w->channel == 4U && w->value == 1000U);
    w = stub_tmr_write_at(3U);
    CHECK(w != NULL && w->tmr == 1U && w->channel == 6U && w->value == 0U);

    /* Direction reversal must write both inputs low before the other side. */
    stub_tmr_clear_writes();
    motor_driver_set_pulse(0U, -750);
    CHECK(TMR4->ccr[TMR_SELECT_CHANNEL_3] == 0U);
    CHECK(TMR4->ccr[TMR_SELECT_CHANNEL_4] == 750U);
    w = stub_tmr_write_at(0U);
    CHECK(w != NULL && w->channel == 4U && w->value == 0U);
    w = stub_tmr_write_at(1U);
    CHECK(w != NULL && w->channel == 6U && w->value == 0U);
    w = stub_tmr_write_at(2U);
    CHECK(w != NULL && w->channel == 4U && w->value == 0U);
    w = stub_tmr_write_at(3U);
    CHECK(w != NULL && w->channel == 6U && w->value == 750U);

    /* M2/id1 TMR9, M3/id2 TMR2, M4/id3 TMR1 CH1/CH2C (C2DT). */
    motor_driver_set_pulse(1U, 5000);
    CHECK(TMR9->ccr[TMR_SELECT_CHANNEL_1] == 4000U);
    CHECK(TMR9->ccr[TMR_SELECT_CHANNEL_2] == 0U);
    motor_driver_set_pulse(2U, -5000);
    CHECK(TMR2->ccr[TMR_SELECT_CHANNEL_1] == 0U);
    CHECK(TMR2->ccr[TMR_SELECT_CHANNEL_2] == 4000U);
    motor_driver_set_pulse(3U, 321);
    CHECK(TMR1->ccr[TMR_SELECT_CHANNEL_1] == 321U);
    CHECK(TMR1->ccr[TMR_SELECT_CHANNEL_2] == 0U);
    motor_driver_set_pulse(3U, -654);
    CHECK(TMR1->ccr[TMR_SELECT_CHANNEL_1] == 0U);
    CHECK(TMR1->ccr[TMR_SELECT_CHANNEL_2] == 654U);

    motor_driver_stop(false);
    CHECK(all_channels_low());
    motor_driver_stop(true);
    CHECK(TMR4->ccr[TMR_SELECT_CHANNEL_3] == 4000U);
    CHECK(TMR4->ccr[TMR_SELECT_CHANNEL_4] == 4000U);
    CHECK(TMR9->ccr[TMR_SELECT_CHANNEL_1] == 4000U);
    CHECK(TMR9->ccr[TMR_SELECT_CHANNEL_2] == 4000U);
    CHECK(TMR2->ccr[TMR_SELECT_CHANNEL_1] == 4000U);
    CHECK(TMR2->ccr[TMR_SELECT_CHANNEL_2] == 4000U);
    CHECK(TMR1->ccr[TMR_SELECT_CHANNEL_1] == 4000U);
    CHECK(TMR1->ccr[TMR_SELECT_CHANNEL_2] == 4000U);
    motor_driver_stop(false);
    CHECK(all_channels_low());
    return 0;
}

static int check_reversal(uint8_t channel, tmr_type *tmr,
                          tmr_channel_select_type ch_a,
                          tmr_channel_select_type ch_b)
{
    const stub_tmr_write_t *w0;
    const stub_tmr_write_t *w1;
    const stub_tmr_write_t *w2;
    const stub_tmr_write_t *w3;

    stub_tmr_clear_writes();
    motor_driver_set_pulse(channel, 120);
    CHECK(tmr->ccr[ch_a] == 120U && tmr->ccr[ch_b] == 0U);
    stub_tmr_clear_writes();
    motor_driver_set_pulse(channel, -240);
    CHECK(tmr->ccr[ch_a] == 0U && tmr->ccr[ch_b] == 240U);
    w0 = stub_tmr_write_at(0U);
    w1 = stub_tmr_write_at(1U);
    w2 = stub_tmr_write_at(2U);
    w3 = stub_tmr_write_at(3U);
    CHECK(w0 != NULL && w0->channel == (uint8_t)ch_a && w0->value == 0U);
    CHECK(w1 != NULL && w1->channel == (uint8_t)ch_b && w1->value == 0U);
    CHECK(w2 != NULL && w2->channel == (uint8_t)ch_a && w2->value == 0U);
    CHECK(w3 != NULL && w3->channel == (uint8_t)ch_b && w3->value == 240U);
    return 0;
}

static int test_reversal_all_channels(void)
{
    stub_motion_reset_all();
    CHECK(motor_driver_init() == 0);
    if (check_reversal(0U, TMR4, TMR_SELECT_CHANNEL_3,
                       TMR_SELECT_CHANNEL_4) != 0 ||
        check_reversal(1U, TMR9, TMR_SELECT_CHANNEL_1,
                       TMR_SELECT_CHANNEL_2) != 0 ||
        check_reversal(2U, TMR2, TMR_SELECT_CHANNEL_1,
                       TMR_SELECT_CHANNEL_2) != 0 ||
        check_reversal(3U, TMR1, TMR_SELECT_CHANNEL_1,
                       TMR_SELECT_CHANNEL_2) != 0) {
        return 1;
    }
    return 0;
}

static int test_init_failure_parks(void)
{
    stub_motion_reset_all();
    stub_tmr_corrupt_cctrl(TMR4, 0x0100U);
    CHECK(motor_driver_init() == -1);
    CHECK(!motor_driver_ready());
    CHECK(all_channels_low());
    motor_driver_set_pulse(0U, 1000);
    CHECK(all_channels_low());
    return 0;
}

static int test_tmr1_oen_failure_parks(void)
{
    stub_motion_reset_all();
    stub_tmr_corrupt_oen(TMR1);
    CHECK(motor_driver_init() == -1);
    CHECK(!motor_driver_ready());
    CHECK(TMR1->brk_bit.oen == 0U);
    CHECK(all_channels_low());
    motor_driver_set_pulse(3U, 1000);
    CHECK(all_channels_low());
    return 0;
}

int main(void)
{
    if (test_init_and_masks() != 0 ||
        test_apply_pulse_and_zero_first() != 0 ||
        test_reversal_all_channels() != 0 ||
        test_init_failure_parks() != 0 ||
        test_tmr1_oen_failure_parks() != 0) {
        return 1;
    }
    printf("test_motor_driver PASS\n");
    return 0;
}
