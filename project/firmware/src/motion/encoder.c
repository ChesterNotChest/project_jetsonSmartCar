/*
 * route_car four-channel quadrature encoder using EXINT strong vectors.
 * Physical M1..M4 follow the known iCar id0..id3 channel pairs:
 *   M1/id0 PB14/PB15 EXINT14 (shared EXINT15_10)
 *   M2/id1 PB8/PB9   EXINT8  (shared EXINT9_5)
 *   M3/id2 PA2/PA3   EXINT2  (own EXINT2)
 *   M4/id3 PB0/PB1   EXINT0  (own EXINT0)
 * Only the A phase is on EXINT (both edges); B is sampled in the handler.
 * Counts are int32_t per physical M channel and are cleared in one short
 * interrupt-locked section. encoder_sign/wheel_map are applied outside it.
 */
#include "encoder.h"

#include <stddef.h>

#include "at32f403a_407.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_exint.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_misc.h"
#include "los_interrupt.h"
#include "wheel_map.h"

#define ENCODER_EXINT_LINES \
    (EXINT_LINE_0 | EXINT_LINE_2 | EXINT_LINE_8 | EXINT_LINE_14)

typedef struct {
    uint32_t line;
    gpio_type *port;
    uint16_t phase_a;
    uint16_t phase_b;
} encoder_hw_map_t;

static volatile int32_t s_encoder_counts[ENCODER_CHANNEL_COUNT];

static inline void encoder_edge(uint32_t line, gpio_type *port,
                                uint16_t phase_a, uint16_t phase_b,
                                uint8_t channel)
{
    flag_status a;
    flag_status b;

    if (exint_flag_get(line) == RESET) {
        return;
    }
    exint_flag_clear(line);
    a = gpio_input_data_bit_read(port, phase_a);
    b = gpio_input_data_bit_read(port, phase_b);
    s_encoder_counts[channel] += (a == b) ? 1 : -1;
}

__attribute__((used)) void EXINT15_10_IRQHandler(void)
{
    /* M1/id0 encoder: PB14/PB15 on line 14 (shared handler, own flag only). */
    encoder_edge(EXINT_LINE_14, GPIOB, GPIO_PINS_14, GPIO_PINS_15, 0U);
}

__attribute__((used)) void EXINT9_5_IRQHandler(void)
{
    /* M2/id1 encoder: PB8/PB9 on line 8 (shared handler, own flag only). */
    encoder_edge(EXINT_LINE_8, GPIOB, GPIO_PINS_8, GPIO_PINS_9, 1U);
}

__attribute__((used)) void EXINT2_IRQHandler(void)
{
    /* M3/id2 encoder: PA2/PA3 on line 2. */
    encoder_edge(EXINT_LINE_2, GPIOA, GPIO_PINS_2, GPIO_PINS_3, 2U);
}

__attribute__((used)) void EXINT0_IRQHandler(void)
{
    /* M4/id3 encoder: PB0/PB1 on line 0. */
    encoder_edge(EXINT_LINE_0, GPIOB, GPIO_PINS_0, GPIO_PINS_1, 3U);
}

int encoder_init(void)
{
    gpio_init_type gpio;
    exint_init_type exint;

    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);

    gpio_default_para_init(&gpio);
    gpio.gpio_mode = GPIO_MODE_INPUT;
    gpio.gpio_pull = GPIO_PULL_NONE;
    gpio.gpio_pins = GPIO_PINS_2 | GPIO_PINS_3;
    gpio_init(GPIOA, &gpio);
    gpio.gpio_pins = GPIO_PINS_0 | GPIO_PINS_1 | GPIO_PINS_8 |
                     GPIO_PINS_9 | GPIO_PINS_14 | GPIO_PINS_15;
    gpio_init(GPIOB, &gpio);

    gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOB, GPIO_PINS_SOURCE0);
    gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOA, GPIO_PINS_SOURCE2);
    gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOB, GPIO_PINS_SOURCE8);
    gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOB, GPIO_PINS_SOURCE14);

    exint_default_para_init(&exint);
    exint.line_enable = TRUE;
    exint.line_mode = EXINT_LINE_INTERRUPUT;
    exint.line_select = ENCODER_EXINT_LINES;
    exint.line_polarity = EXINT_TRIGGER_BOTH_EDGE;
    exint_flag_clear(ENCODER_EXINT_LINES);
    exint_init(&exint);

    nvic_irq_enable(EXINT0_IRQn, 1U, 0U);
    nvic_irq_enable(EXINT2_IRQn, 1U, 0U);
    nvic_irq_enable(EXINT9_5_IRQn, 1U, 0U);
    nvic_irq_enable(EXINT15_10_IRQn, 1U, 0U);

    if ((EXINT->inten & ENCODER_EXINT_LINES) != ENCODER_EXINT_LINES ||
        (EXINT->polcfg1 & ENCODER_EXINT_LINES) != ENCODER_EXINT_LINES ||
        (EXINT->polcfg2 & ENCODER_EXINT_LINES) != ENCODER_EXINT_LINES) {
        return -1;
    }
    return 0;
}

void encoder_read_and_clear(int32_t physical_counts[ENCODER_CHANNEL_COUNT])
{
    uint32_t state;
    uint8_t i;

    if (physical_counts == NULL) {
        return;
    }
    state = LOS_IntLock();
    for (i = 0U; i < ENCODER_CHANNEL_COUNT; i++) {
        physical_counts[i] = s_encoder_counts[i];
        s_encoder_counts[i] = 0;
    }
    LOS_IntRestore(state);
}

void encoder_read_logical(const uint8_t wheel_map[4],
                          const int8_t encoder_sign[4],
                          int32_t logical_counts[4])
{
    int32_t physical[ENCODER_CHANNEL_COUNT];
    uint8_t i;

    if (logical_counts == NULL) {
        return;
    }
    encoder_read_and_clear(physical);
    if (wheel_map == NULL || encoder_sign == NULL ||
        !wheel_map_is_valid(wheel_map) || !wheel_signs_valid(encoder_sign)) {
        for (i = 0U; i < ENCODER_CHANNEL_COUNT; i++) {
            logical_counts[i] = 0;
        }
        return;
    }
    wheel_map_encoder_to_logical(wheel_map, encoder_sign, physical,
                                 logical_counts);
}

void encoder_clear_counts(void)
{
    uint32_t state;
    uint8_t i;

    state = LOS_IntLock();
    for (i = 0U; i < ENCODER_CHANNEL_COUNT; i++) {
        s_encoder_counts[i] = 0;
    }
    LOS_IntRestore(state);
}
