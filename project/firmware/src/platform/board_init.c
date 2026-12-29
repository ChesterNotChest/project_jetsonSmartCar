#include "board_init.h"

#include "at32f403a_407.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"

/* Linker symbols from AT32F403AxC_FLASH.ld. */
extern unsigned int __heap_start;
extern unsigned int __heap_end;
extern unsigned int __stack_limit;
extern unsigned int __stack_end;

typedef struct {
    gpio_type *port;
    uint16_t pin;
} board_pin_t;

/* M1/id0 PD14/PD15, M2/id1 PE5/PE6, M3/id2 PA0/PA1, M4/id3 PE9/PE10. */
static const board_pin_t s_motor_pins[] = {
    {GPIOD, GPIO_PINS_14}, {GPIOD, GPIO_PINS_15},
    {GPIOE, GPIO_PINS_5}, {GPIOE, GPIO_PINS_6},
    {GPIOA, GPIO_PINS_0}, {GPIOA, GPIO_PINS_1},
    {GPIOE, GPIO_PINS_9}, {GPIOE, GPIO_PINS_10},
};

static board_led_mode_t s_led_mode = BOARD_LED_MODE_STANDBY;
static bool s_led_on;
static uint32_t s_led_ticks;
static uint32_t s_reset_flags;

static void board_enable_clocks(void)
{
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, AT_TRUE);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, AT_TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, AT_TRUE);
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, AT_TRUE);
    crm_periph_clock_enable(CRM_GPIOD_PERIPH_CLOCK, AT_TRUE);
    crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, AT_TRUE);
}

static void board_led_write(bool on)
{
    if (on) {
        gpio_bits_set(GPIOC, GPIO_PINS_1);
    } else {
        gpio_bits_reset(GPIOC, GPIO_PINS_1);
    }
    s_led_on = on;
}

void board_park_motors(void)
{
    gpio_init_type gpio;
    uint32_t i;

    gpio_default_para_init(&gpio);
    gpio.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio.gpio_mode = GPIO_MODE_OUTPUT;
    gpio.gpio_pull = GPIO_PULL_NONE;

    for (i = 0; i < (uint32_t)(sizeof(s_motor_pins) / sizeof(s_motor_pins[0])); i++) {
        gpio.gpio_pins = s_motor_pins[i].pin;
        /* Set output latch low before switching the pin to output mode. */
        gpio_bits_reset(s_motor_pins[i].port, s_motor_pins[i].pin);
        gpio_init(s_motor_pins[i].port, &gpio);
    }
}

static void board_led_hw_init(void)
{
    gpio_init_type gpio;

    gpio_default_para_init(&gpio);
    gpio.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio.gpio_mode = GPIO_MODE_OUTPUT;
    gpio.gpio_pull = GPIO_PULL_NONE;
    gpio.gpio_pins = GPIO_PINS_1;
    gpio_bits_reset(GPIOC, GPIO_PINS_1);
    gpio_init(GPIOC, &gpio);
    s_led_on = false;
}

/* Adapted from yggdts' PC8 startup state (origin/ls@960261d). */
static void board_pm25_led_hw_init(void)
{
    gpio_init_type gpio;

    gpio_default_para_init(&gpio);
    gpio.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio.gpio_mode = GPIO_MODE_OUTPUT;
    gpio.gpio_pull = GPIO_PULL_UP;
    gpio.gpio_pins = GPIO_PINS_8;
    /* Load the inactive level before enabling the output driver. */
    gpio_bits_set(GPIOC, GPIO_PINS_8);
    gpio_init(GPIOC, &gpio);
}

static void board_snapshot_reset_flags(void)
{
    uint32_t flags = 0U;

    if (crm_flag_get(CRM_POR_RESET_FLAG) != RESET) {
        flags |= BOARD_RESET_FLAG_POWER_ON;
    }
    if (crm_flag_get(CRM_NRST_RESET_FLAG) != RESET) {
        flags |= BOARD_RESET_FLAG_PIN;
    }
    if (crm_flag_get(CRM_SW_RESET_FLAG) != RESET) {
        flags |= BOARD_RESET_FLAG_SOFTWARE;
    }
    if (crm_flag_get(CRM_WDT_RESET_FLAG) != RESET) {
        flags |= BOARD_RESET_FLAG_WATCHDOG;
    }
    if (crm_flag_get(CRM_WWDT_RESET_FLAG) != RESET) {
        flags |= BOARD_RESET_FLAG_WWDT;
    }
    if (crm_flag_get(CRM_LOWPOWER_RESET_FLAG) != RESET) {
        flags |= BOARD_RESET_FLAG_LOW_POWER;
    }
    s_reset_flags = flags;
    crm_flag_clear(CRM_ALL_RESET_FLAG);
}

void board_early_park(void)
{
    board_enable_clocks();
    board_park_motors();
}

void board_init(void)
{
    board_early_park();
    board_pm25_led_hw_init();
    board_led_hw_init();
    board_snapshot_reset_flags();
    board_led_set_mode(BOARD_LED_MODE_STANDBY);
}

void board_led_set_mode(board_led_mode_t mode)
{
    s_led_mode = mode;
    s_led_ticks = 0U;
    if (mode == BOARD_LED_MODE_RUNNING || mode == BOARD_LED_MODE_FAULT) {
        board_led_write(true);
    } else {
        board_led_write(false);
    }
}

void board_led_tick(void)
{
    uint32_t period;

    if (s_led_mode == BOARD_LED_MODE_RUNNING) {
        if (!s_led_on) {
            board_led_write(true);
        }
        return;
    }

    /* 10 ms motion-thread tick: standby 1 Hz (50 ticks per half period),
     * fault 5 Hz (10 ticks per half period). */
    period = (s_led_mode == BOARD_LED_MODE_FAULT) ? 10U : 50U;
    s_led_ticks++;
    if (s_led_ticks >= period) {
        s_led_ticks = 0U;
        board_led_write(!s_led_on);
    }
}

board_led_mode_t board_led_mode(void)
{
    return s_led_mode;
}

bool board_led_is_on(void)
{
    return s_led_on;
}

uint32_t board_reset_flags(void)
{
    return s_reset_flags;
}

board_reset_reason_t board_reset_reason(void)
{
    if ((s_reset_flags & BOARD_RESET_FLAG_WATCHDOG) != 0U) {
        return BOARD_RESET_WATCHDOG;
    }
    if ((s_reset_flags & BOARD_RESET_FLAG_WWDT) != 0U) {
        return BOARD_RESET_WINDOW_WATCHDOG;
    }
    if ((s_reset_flags & BOARD_RESET_FLAG_POWER_ON) != 0U) {
        return BOARD_RESET_POWER_ON;
    }
    if ((s_reset_flags & BOARD_RESET_FLAG_PIN) != 0U) {
        return BOARD_RESET_PIN;
    }
    if ((s_reset_flags & BOARD_RESET_FLAG_SOFTWARE) != 0U) {
        return BOARD_RESET_SOFTWARE;
    }
    if ((s_reset_flags & BOARD_RESET_FLAG_LOW_POWER) != 0U) {
        return BOARD_RESET_LOW_POWER;
    }
    return BOARD_RESET_UNKNOWN;
}

bool board_heap_range_valid(uintptr_t heap_start, uintptr_t heap_end,
                            uintptr_t stack_limit, uintptr_t stack_end,
                            uintptr_t ram_top)
{
    return heap_start >= (uintptr_t)ROUTE_CAR_RAM_BASE_ADDR &&
           heap_start < heap_end &&
           heap_end <= stack_limit &&
           stack_limit < stack_end &&
           stack_end <= ram_top;
}

bool board_check_linker_heap(void)
{
    return board_heap_range_valid((uintptr_t)&__heap_start,
                                  (uintptr_t)&__heap_end,
                                  (uintptr_t)&__stack_limit,
                                  (uintptr_t)&__stack_end,
                                  (uintptr_t)ROUTE_CAR_RAM_TOP_ADDR);
}
