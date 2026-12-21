#ifndef AT32F403A_407_GPIO_MOTION_STUB_H
#define AT32F403A_407_GPIO_MOTION_STUB_H

#include "at32f403a_407.h"

typedef struct {
    uint32_t tag;
} gpio_type;

#define GPIOA ((gpio_type *)0x40010800UL)
#define GPIOB ((gpio_type *)0x40010C00UL)
#define GPIOC ((gpio_type *)0x40011000UL)
#define GPIOD ((gpio_type *)0x40011400UL)
#define GPIOE ((gpio_type *)0x40011800UL)

#define GPIO_PINS_0  (0x0001U)
#define GPIO_PINS_1  (0x0002U)
#define GPIO_PINS_2  (0x0004U)
#define GPIO_PINS_3  (0x0008U)
#define GPIO_PINS_4  (0x0010U)
#define GPIO_PINS_5  (0x0020U)
#define GPIO_PINS_6  (0x0040U)
#define GPIO_PINS_7  (0x0080U)
#define GPIO_PINS_8  (0x0100U)
#define GPIO_PINS_9  (0x0200U)
#define GPIO_PINS_10 (0x0400U)
#define GPIO_PINS_11 (0x0800U)
#define GPIO_PINS_12 (0x1000U)
#define GPIO_PINS_13 (0x2000U)
#define GPIO_PINS_14 (0x4000U)
#define GPIO_PINS_15 (0x8000U)

#define TMR2_MUX_10 (1UL << 20)
#define TMR4_MUX    (1UL << 21)
#define TMR9_MUX    (1UL << 22)

typedef uint32_t gpio_output_type;
#define GPIO_OUTPUT_PUSH_PULL  0U
#define GPIO_OUTPUT_OPEN_DRAIN 4U

typedef uint32_t gpio_pull_type;
#define GPIO_PULL_NONE 0x04U
#define GPIO_PULL_UP   0x18U
#define GPIO_PULL_DOWN 0x28U

typedef uint32_t gpio_mode_type;
#define GPIO_MODE_INPUT  0x00U
#define GPIO_MODE_MUX    0x08U
#define GPIO_MODE_OUTPUT 0x10U
#define GPIO_MODE_ANALOG 0x20U

typedef uint32_t gpio_drive_type;
#define GPIO_DRIVE_STRENGTH_STRONGER 0U

typedef enum {
    GPIO_PINS_SOURCE0 = 0x00,
    GPIO_PINS_SOURCE1 = 0x01,
    GPIO_PINS_SOURCE2 = 0x02,
    GPIO_PINS_SOURCE3 = 0x03,
    GPIO_PINS_SOURCE4 = 0x04,
    GPIO_PINS_SOURCE5 = 0x05,
    GPIO_PINS_SOURCE6 = 0x06,
    GPIO_PINS_SOURCE7 = 0x07,
    GPIO_PINS_SOURCE8 = 0x08,
    GPIO_PINS_SOURCE9 = 0x09,
    GPIO_PINS_SOURCE10 = 0x0A,
    GPIO_PINS_SOURCE11 = 0x0B,
    GPIO_PINS_SOURCE12 = 0x0C,
    GPIO_PINS_SOURCE13 = 0x0D,
    GPIO_PINS_SOURCE14 = 0x0E,
    GPIO_PINS_SOURCE15 = 0x0F,
} gpio_pins_source_type;

typedef enum {
    GPIO_PORT_SOURCE_GPIOA = 0x00,
    GPIO_PORT_SOURCE_GPIOB = 0x01,
    GPIO_PORT_SOURCE_GPIOC = 0x02,
    GPIO_PORT_SOURCE_GPIOD = 0x03,
    GPIO_PORT_SOURCE_GPIOE = 0x04,
} gpio_port_source_type;

typedef struct {
    uint32_t gpio_pins;
    gpio_output_type gpio_out_type;
    gpio_pull_type gpio_pull;
    gpio_mode_type gpio_mode;
    gpio_drive_type gpio_drive_strength;
} gpio_init_type;

void gpio_default_para_init(gpio_init_type *gpio_init_struct);
void gpio_init(gpio_type *gpio_x, gpio_init_type *gpio_init_struct);
void gpio_bits_set(gpio_type *gpio_x, uint16_t pins);
void gpio_bits_reset(gpio_type *gpio_x, uint16_t pins);
flag_status gpio_input_data_bit_read(gpio_type *gpio_x, uint16_t pins);
void gpio_pin_remap_config(uint32_t gpio_remap, confirm_state new_state);
void gpio_exint_line_config(gpio_port_source_type gpio_port_source,
                            gpio_pins_source_type gpio_pin_source);

#endif
