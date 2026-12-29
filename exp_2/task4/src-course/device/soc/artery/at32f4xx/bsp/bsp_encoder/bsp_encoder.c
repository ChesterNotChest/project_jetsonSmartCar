/*
 * Course task 17 encoder BSP, adapted to the real course package.
 *
 * Encoder M1..M4 follow the working route_car encoder mapping in
 * project/firmware/src/motion/encoder.c (verified on the car):
 *   M1 = PB14 / PB15  EXINT14 (shared EXINT15_10)
 *   M2 = PB8  / PB9   EXINT8  (shared EXINT9_5)
 *   M3 = PA2  / PA3   EXINT2
 *   M4 = PB0  / PB1   EXINT0
 * Only the A phase is on EXINT (both edges); B is sampled in the handler.
 * The older schematic/self-derived tables used PB13/PB12 and PB9/PB8 for
 * M1/M2 and are superseded by the working project mapping above.
 *
 * The interrupt path is deliberately the Flash-vector path:
 *   target_config.h in this package has
 *   LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT = 0
 * so the strong EXINTx_IRQHandler() symbols below replace the weak
 * Default_Handler entries from startup_at32f403a_407.s.  The libraries are
 * linked with --whole-archive, otherwise a weak vector reference would not
 * pull these objects out of the archive.
 */
#include "bsp_encoder.h"

#include <stdio.h>

#include "at32f403a_407_crm.h"
#include "at32f403a_407_exint.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_misc.h"
#include "los_interrupt.h"
#include "target_config.h"

#if LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT
#error "This BSP targets LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=0; use LOS_HwiCreate for RAM-vector builds."
#endif

#define ENCODER_EXINT_LINES (EXINT_LINE_0 | EXINT_LINE_2 | EXINT_LINE_8 | EXINT_LINE_14)

typedef struct {
    uint32_t line;
    gpio_type *port;
    uint16_t phase_a;
    uint16_t phase_b;
    uint8_t pin_a_num;
    uint8_t pin_b_num;
    const char *name;
    const char *irq_name;
} Encoder_Map;

static const Encoder_Map g_encoder_map[ENCODER_MAX] = {
    {EXINT_LINE_14, GPIOB, GPIO_PINS_14, GPIO_PINS_15, 14, 15, "M1", "EXINT15_10"},
    {EXINT_LINE_8,  GPIOB, GPIO_PINS_8,  GPIO_PINS_9,  8,  9,  "M2", "EXINT9_5"},
    {EXINT_LINE_2,  GPIOA, GPIO_PINS_2,  GPIO_PINS_3,  2,  3,  "M3", "EXINT2"},
    {EXINT_LINE_0,  GPIOB, GPIO_PINS_0,  GPIO_PINS_1,  0,  1,  "M4", "EXINT0"},
};

static volatile int32_t g_encoder_counts[ENCODER_MAX];

/*
 * Per-wheel calibration knob.  All +1 is the tutorial/project convention:
 *   A == B -> +1, A != B -> -1.
 * The actual forward phase order depends on the motor/encoder wiring and
 * has not been measured.  Change one entry to -1 after a bench direction
 * check; do not hide an unexpected sign in the speed formula.
 */
static const int8_t g_encoder_sign[ENCODER_MAX] = {1, 1, 1, 1};

/*
 * One A-phase edge.  The tutorial/project convention is:
 *   A == B -> +1, A != B -> -1
 * because only the A phase is on EXINT; B is sampled at the edge.
 * Swapping A/B or changing g_encoder_sign is the per-wheel calibration knob.
 */
static inline void encoder_edge(uint32_t line, gpio_type *port,
                                uint16_t phase_a, uint16_t phase_b,
                                uint8_t motor_index)
{
    flag_status a;
    flag_status b;
    int32_t step;

    if (exint_flag_get(line) == RESET) {
        return;
    }
    exint_flag_clear(line);

    a = gpio_input_data_bit_read(port, phase_a);
    b = gpio_input_data_bit_read(port, phase_b);
    step = (a == b) ? 1 : -1;
    g_encoder_counts[motor_index] += step * g_encoder_sign[motor_index];
}

/*
 * Strong Flash-vector handlers.  The names must match the vector table in
 * device/soc/artery/at32f4xx/liteos_m/startup/startup_at32f403a_407.s.
 * Each shared IRQ checks its own line so unrelated lines are not counted.
 */
__attribute__((used)) void EXINT2_IRQHandler(void)
{
    encoder_edge(EXINT_LINE_2, GPIOA, GPIO_PINS_2, GPIO_PINS_3,
                 ENCODER_ID_M3);
}

__attribute__((used)) void EXINT0_IRQHandler(void)
{
    encoder_edge(EXINT_LINE_0, GPIOB, GPIO_PINS_0, GPIO_PINS_1,
                 ENCODER_ID_M4);
}

__attribute__((used)) void EXINT15_10_IRQHandler(void)
{
    encoder_edge(EXINT_LINE_14, GPIOB, GPIO_PINS_14, GPIO_PINS_15,
                 ENCODER_ID_M1);
}

__attribute__((used)) void EXINT9_5_IRQHandler(void)
{
    encoder_edge(EXINT_LINE_8, GPIOB, GPIO_PINS_8, GPIO_PINS_9,
                 ENCODER_ID_M2);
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

    /* main() already set NVIC_PRIORITY_GROUP_2; do not change the grouping
     * here.  Priorities 1/0 are valid in that grouping. */
    nvic_irq_enable(EXINT0_IRQn, 1, 0);
    nvic_irq_enable(EXINT2_IRQn, 1, 0);
    nvic_irq_enable(EXINT9_5_IRQn, 1, 0);
    nvic_irq_enable(EXINT15_10_IRQn, 1, 0);

    if ((EXINT->inten & ENCODER_EXINT_LINES) != ENCODER_EXINT_LINES ||
        (EXINT->polcfg1 & ENCODER_EXINT_LINES) != ENCODER_EXINT_LINES ||
        (EXINT->polcfg2 & ENCODER_EXINT_LINES) != ENCODER_EXINT_LINES) {
        printf("[ENCODER] init NG: inten=0x%lx pol1=0x%lx pol2=0x%lx\n",
               (unsigned long)EXINT->inten, (unsigned long)EXINT->polcfg1,
               (unsigned long)EXINT->polcfg2);
        return -1;
    }

    printf("[ENCODER] init OK (route_car project pin mapping, "
           "compile-verified only)\n");
    return 0;
}

void encoder_read_and_clear(int32_t counts[ENCODER_MAX])
{
    uint32_t state = LOS_IntLock();
    uint8_t i;

    for (i = 0; i < ENCODER_MAX; i++) {
        counts[i] = g_encoder_counts[i];
        g_encoder_counts[i] = 0;
    }
    LOS_IntRestore(state);
}

void encoder_log_config(void)
{
    uint8_t i;

    printf("[ENCODER] path: LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=%d "
           "(Flash vectors, no LOS_HwiCreate)\n",
           LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT);
    for (i = 0; i < ENCODER_MAX; i++) {
        const Encoder_Map *map = &g_encoder_map[i];
        printf("[ENCODER] %s: A=P%s%u B=P%s%u line=%lu IRQ=%s\n",
               map->name,
               (map->port == GPIOA) ? "A" : "B", (unsigned)map->pin_a_num,
               (map->port == GPIOA) ? "A" : "B", (unsigned)map->pin_b_num,
               (unsigned long)map->line, map->irq_name);
    }
    printf("[ENCODER] PPR=%d gear=%d A-both-edges=%d -> %d counts/output-rev\n",
           ENCODER_PPR, ENCODER_GEAR_RATIO, ENCODER_EDGES_PER_PULSE,
           ENCODER_COUNTS_PER_OUTPUT_REV);
    printf("[ENCODER] counts are int32; read+clear is one short "
           "LOS_IntLock/LOS_IntRestore section\n");
    printf("[ENCODER] note: tutorial divides by 616 (56*11) while its ISR "
           "counts both A edges; 1232 is the consistent theoretical value\n");
}
