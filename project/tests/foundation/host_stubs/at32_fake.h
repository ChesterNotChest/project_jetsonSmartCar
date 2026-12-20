/*
 * at32_fake.h - AT32 GPIO/USART 寄存器层主机桩（tests/foundation 专用）
 *
 * 供 board_init.c（-DROUTE_CAR_HOST_TEST）与 uart1_port.c
 * （-DUART1_PORT_HOST_TEST）在 x86 主机编译使用；通过 -include 注入。
 * GPIO 引脚位值与真实 SDK 一致（GPIO_PINS_n = 1<<n，低 16 位）。
 */
#ifndef AT32_FAKE_H
#define AT32_FAKE_H

#include <stdint.h>

#define TRUE 1
#define RESET 0
#define SET 1

/* ---- GPIO ---- */
typedef struct {
    volatile uint32_t odt;   /* 输出状态（clr/scr 同步维护） */
    volatile uint32_t clr;
    volatile uint32_t scr;
} gpio_type;

#define GPIOA ((gpio_type *)&g_fake_gpio[0])
#define GPIOB ((gpio_type *)&g_fake_gpio[1])
#define GPIOC ((gpio_type *)&g_fake_gpio[2])
#define GPIOD ((gpio_type *)&g_fake_gpio[3])
#define GPIOE ((gpio_type *)&g_fake_gpio[4])

#define GPIO_PINS_0  0x0001u
#define GPIO_PINS_1  0x0002u
#define GPIO_PINS_2  0x0004u
#define GPIO_PINS_3  0x0008u
#define GPIO_PINS_4  0x0010u
#define GPIO_PINS_5  0x0020u
#define GPIO_PINS_6  0x0040u
#define GPIO_PINS_7  0x0080u
#define GPIO_PINS_8  0x0100u
#define GPIO_PINS_9  0x0200u
#define GPIO_PINS_10 0x0400u
#define GPIO_PINS_11 0x0800u
#define GPIO_PINS_12 0x1000u
#define GPIO_PINS_13 0x2000u
#define GPIO_PINS_14 0x4000u
#define GPIO_PINS_15 0x8000u

#define CRM_GPIOA_PERIPH_CLOCK 1
#define CRM_GPIOB_PERIPH_CLOCK 2
#define CRM_GPIOC_PERIPH_CLOCK 3
#define CRM_GPIOD_PERIPH_CLOCK 4
#define CRM_GPIOE_PERIPH_CLOCK 5

#define GPIO_DRIVE_STRENGTH_STRONGER 2
#define GPIO_OUTPUT_PUSH_PULL 1
#define GPIO_MODE_OUTPUT 1
#define GPIO_MODE_INPUT 2
#define GPIO_MODE_MUX 3
#define GPIO_PULL_NONE 0
#define GPIO_PULL_UP 1
#define GPIO_PULL_DOWN 2

typedef struct {
    uint32_t gpio_drive_strength;
    uint32_t gpio_out_type;
    uint32_t gpio_mode;
    uint16_t gpio_pins;
    uint32_t gpio_pull;
} gpio_init_type;

void crm_periph_clock_enable(int periph, int enable);
void gpio_default_para_init(gpio_init_type *cfg);
void gpio_init(gpio_type *gpio, const gpio_init_type *cfg);
void gpio_bits_reset(gpio_type *gpio, uint16_t pins);
void gpio_bits_set(gpio_type *gpio, uint16_t pins);

/* ---- USART ---- */
typedef struct {
    volatile uint32_t sr;   /* 位 0x80=TDBE 0x20=RDBF 0x08=ROERR 0x02=FERR 0x04=NERR */
    volatile uint32_t dt;
} usart_type;

#define USART1 ((usart_type *)&g_fake_usart)

#define USART_RDBF_FLAG 0x00000020u
#define USART_TDBE_FLAG 0x00000080u
#define USART_FERR_FLAG 0x00000002u
#define USART_NERR_FLAG 0x00000004u
#define USART_ROERR_FLAG 0x00000008u
#define USART_RDBF_INT 5u
#define USART_ERR_INT 14u
#define USART1_IRQn 37

typedef int32_t flag_status;

flag_status usart_flag_get(usart_type *usart, uint32_t flag);
void usart_flag_clear(usart_type *usart, uint32_t flag);
uint16_t usart_data_receive(usart_type *usart);
void usart_data_transmit(usart_type *usart, uint16_t data);
void usart_interrupt_enable(usart_type *usart, uint32_t int_id, int enable);
void nvic_irq_enable(int irqn, uint32_t preempt, uint32_t sub);

/* ---- 测试观测点 ---- */
extern gpio_type g_fake_gpio[5];
extern usart_type g_fake_usart;
extern int g_fake_crm_enables[16];       /* 外设时钟使能计数 */
extern int g_fake_nvic_enables[24];      /* {irqn, preempt, sub} 记录 */
extern int g_fake_usart_int_enables[8];  /* 使能的中断 ID 记录 */
extern int g_fake_nvic_count;
extern int g_fake_usart_int_count;

typedef struct {
    int port;              /* 0=A..4=E */
    uint32_t mode;
    uint16_t pins;
    uint32_t pull;
} gpio_init_record_t;
extern gpio_init_record_t g_fake_gpio_init_log[32];
extern int g_fake_gpio_init_count;

void at32_fake_reset(void);

#endif /* AT32_FAKE_H */
