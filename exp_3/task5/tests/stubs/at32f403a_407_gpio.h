#ifndef TEST_AT32F403A_407_GPIO_H
#define TEST_AT32F403A_407_GPIO_H

#include <stdint.h>
#include "at32f403a_407.h"

#define GPIO_OUTPUT_OPEN_DRAIN 0x11U
#define GPIO_OUTPUT_PUSH_PULL 0x12U
#define GPIO_PULL_UP 0x21U
#define GPIO_PULL_NONE 0x22U
#define GPIO_MODE_MUX 0x31U
#define GPIO_MODE_INPUT 0x32U
#define GPIO_MODE_OUTPUT 0x33U
#define I2C1_MUX 0x45U
#define GPIO_DRIVE_STRENGTH_MODERATE 0x41U
#define GPIO_DRIVE_STRENGTH_STRONGER 0x42U
#define GPIO_PINS_6 0x0040U
#define GPIO_PINS_7 0x0080U
#define GPIO_PINS_8 0x0100U
#define GPIO_PINS_9 0x0200U

typedef struct
{
    uint32_t gpio_pins;
    uint32_t gpio_mode;
    uint32_t gpio_out_type;
    uint32_t gpio_pull;
    uint32_t gpio_drive_strength;
} gpio_init_type;

typedef struct
{
    uint32_t id;
} gpio_type;

extern gpio_type *GPIOA;
extern gpio_type *GPIOB;
extern gpio_type *GPIOC;
extern gpio_type *GPIOE;

void gpio_default_para_init(gpio_init_type *gpio_init_struct);
void gpio_init(gpio_type *gpio_x, gpio_init_type *gpio_init_struct);
flag_status gpio_input_data_bit_read(gpio_type *gpio_x, uint16_t pins);
void gpio_bits_set(gpio_type *gpio_x, uint16_t pins);
void gpio_bits_reset(gpio_type *gpio_x, uint16_t pins);
void gpio_pin_remap_config(uint32_t remap, confirm_state enable);

#endif
