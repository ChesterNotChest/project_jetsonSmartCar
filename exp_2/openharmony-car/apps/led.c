#include "course_common.h"

static void bsp_led_init(void)
{
    gpio_init_type configuration;
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, TRUE);
    gpio_default_para_init(&configuration);
    configuration.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    configuration.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    configuration.gpio_mode = GPIO_MODE_OUTPUT;
    configuration.gpio_pins = GPIO_PINS_1;
    configuration.gpio_pull = GPIO_PULL_NONE;
    gpio_bits_reset(GPIOC, GPIO_PINS_1);
    gpio_init(GPIOC, &configuration);
}

static void LED_Task(void *argument)
{
    (void)argument;
    while (1) {
        gpio_bits_set(GPIOC, GPIO_PINS_1);
        printf("led on\n");
        course_delay_ms(500);
        gpio_bits_reset(GPIOC, GPIO_PINS_1);
        printf("led off\n");
        course_delay_ms(500);
    }
}

static void MainEntry(void)
{
    bsp_led_init();
    course_start(LED_Task, "LED_Task");
}

APP_FEATURE_INIT(MainEntry);
