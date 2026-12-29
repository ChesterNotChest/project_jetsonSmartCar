#include <inttypes.h>
#include "motor.h"
#include "los_interrupt.h"

static volatile int32_t encoder_counts[MAX_MOTOR];

static void encoder_edge(uint32_t line, gpio_type *port,
    uint16_t phase_a, uint16_t phase_b, uint32_t motor_index)
{
    if (exint_flag_get(line) == RESET) {
        return;
    }
    exint_flag_clear(line);
    if (gpio_input_data_bit_read(port, phase_a) == gpio_input_data_bit_read(port, phase_b)) {
        encoder_counts[motor_index]++;
    } else {
        encoder_counts[motor_index]--;
    }
}

#if LOSCFG_PLATFORM_HWI_WITH_ARG
#define ENCODER_IRQ_ARGUMENT void *argument
#define ENCODER_IRQ_UNUSED (void)argument
#else
#define ENCODER_IRQ_ARGUMENT void
#define ENCODER_IRQ_UNUSED (void)0
#endif

static void EncoderLine0(ENCODER_IRQ_ARGUMENT)
{
    ENCODER_IRQ_UNUSED;
    encoder_edge(EXINT_LINE_0, GPIOB, GPIO_PINS_0, GPIO_PINS_1, MOTOR_ID_M2);
}

static void EncoderLine2(ENCODER_IRQ_ARGUMENT)
{
    ENCODER_IRQ_UNUSED;
    encoder_edge(EXINT_LINE_2, GPIOA, GPIO_PINS_2, GPIO_PINS_3, MOTOR_ID_M1);
}

static void EncoderLine9(ENCODER_IRQ_ARGUMENT)
{
    ENCODER_IRQ_UNUSED;
    encoder_edge(EXINT_LINE_9, GPIOB, GPIO_PINS_9, GPIO_PINS_8, MOTOR_ID_M4);
}

static void EncoderLine13(ENCODER_IRQ_ARGUMENT)
{
    ENCODER_IRQ_UNUSED;
    encoder_edge(EXINT_LINE_13, GPIOB, GPIO_PINS_13, GPIO_PINS_12, MOTOR_ID_M3);
}

static int encoder_init(void)
{
    gpio_init_type gpio_configuration;
    exint_init_type interrupt_configuration;
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
    gpio_default_para_init(&gpio_configuration);
    gpio_configuration.gpio_mode = GPIO_MODE_INPUT;
    gpio_configuration.gpio_pull = GPIO_PULL_NONE;
    gpio_configuration.gpio_pins = GPIO_PINS_2 | GPIO_PINS_3;
    gpio_init(GPIOA, &gpio_configuration);
    gpio_configuration.gpio_pins = GPIO_PINS_0 | GPIO_PINS_1 | GPIO_PINS_8 |
        GPIO_PINS_9 | GPIO_PINS_12 | GPIO_PINS_13;
    gpio_init(GPIOB, &gpio_configuration);
    gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOB, GPIO_PINS_SOURCE0);
    gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOA, GPIO_PINS_SOURCE2);
    gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOB, GPIO_PINS_SOURCE9);
    gpio_exint_line_config(GPIO_PORT_SOURCE_GPIOB, GPIO_PINS_SOURCE13);
    exint_default_para_init(&interrupt_configuration);
    interrupt_configuration.line_select = EXINT_LINE_0 | EXINT_LINE_2 | EXINT_LINE_9 | EXINT_LINE_13;
    interrupt_configuration.line_enable = FALSE;
    exint_init(&interrupt_configuration);
    exint_flag_clear(interrupt_configuration.line_select);
    if (LOS_HwiCreate(EXINT0_IRQn, 5, 0, EncoderLine0, NULL) != 0 ||
        LOS_HwiCreate(EXINT2_IRQn, 5, 0, EncoderLine2, NULL) != 0 ||
        LOS_HwiCreate(EXINT9_5_IRQn, 5, 0, EncoderLine9, NULL) != 0 ||
        LOS_HwiCreate(EXINT15_10_IRQn, 5, 0, EncoderLine13, NULL) != 0) {
        printf("encoder interrupt registration NG; motors remain uninitialized\n");
        return 0;
    }
    interrupt_configuration.line_enable = TRUE;
    interrupt_configuration.line_mode = EXINT_LINE_INTERRUPUT;
    interrupt_configuration.line_polarity = EXINT_TRIGGER_BOTH_EDGE;
    exint_init(&interrupt_configuration);
    return 1;
}

static void EncoderTask(void *argument)
{
    (void)argument;
    if (!encoder_init()) {
        osThreadExit();
    }
    motor_init();
    tmr_channel_value_set(TMR1, TMR_SELECT_CHANNEL_1, 2500);
    tmr_channel_value_set(TMR2, TMR_SELECT_CHANNEL_2, 2500);
    tmr_channel_value_set(TMR4, TMR_SELECT_CHANNEL_4, 2500);
    tmr_channel_value_set(TMR9, TMR_SELECT_CHANNEL_1, 2500);
    uint32_t previous_tick = osKernelGetTickCount();
    while (1) {
        int32_t snapshot[MAX_MOTOR];
        course_delay_ms(1000);
        uint32_t interrupt_state = LOS_IntLock();
        uint32_t current_tick = osKernelGetTickCount();
        for (uint32_t motor_index = 0; motor_index < MAX_MOTOR; motor_index++) {
            snapshot[motor_index] = encoder_counts[motor_index];
            encoder_counts[motor_index] = 0;
        }
        LOS_IntRestore(interrupt_state);
        printf("encoder raw pulses: 1:%" PRId32 ",2:%" PRId32 ",3:%" PRId32 ",4:%" PRId32
            ", elapsed_ticks=%lu, tick_hz=%lu\n", snapshot[0], snapshot[1], snapshot[2], snapshot[3],
            (unsigned long)(current_tick - previous_tick), (unsigned long)osKernelGetTickFreq());
        previous_tick = current_tick;
    }
}

static void EncoderEntry(void)
{
    printf("COMPILE TRIAL: encoder/motor mapping and pulse scale require hardware acceptance\n");
    course_start(EncoderTask, "encoder_task");
}

APP_FEATURE_INIT(EncoderEntry);
