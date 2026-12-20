/* at32_fake.c - AT32 GPIO/USART 寄存器层主机桩实现 */
#include "at32_fake.h"

gpio_type g_fake_gpio[5];
usart_type g_fake_usart;
int g_fake_crm_enables[16];
int g_fake_nvic_enables[24];
int g_fake_usart_int_enables[8];
int g_fake_nvic_count;
int g_fake_usart_int_count;
gpio_init_record_t g_fake_gpio_init_log[32];
int g_fake_gpio_init_count;

void at32_fake_reset(void)
{
    int i;
    for (i = 0; i < 5; i++) {
        g_fake_gpio[i].odt = 0xFFFFFFFFu;
        g_fake_gpio[i].clr = 0;
        g_fake_gpio[i].scr = 0;
    }
    g_fake_usart.sr = USART_TDBE_FLAG; /* 复位后发送寄存器空 */
    g_fake_usart.dt = 0;
    for (i = 0; i < 16; i++) {
        g_fake_crm_enables[i] = 0;
    }
    for (i = 0; i < 24; i++) {
        g_fake_nvic_enables[i] = 0;
    }
    for (i = 0; i < 8; i++) {
        g_fake_usart_int_enables[i] = 0;
    }
    g_fake_nvic_count = 0;
    g_fake_usart_int_count = 0;
    g_fake_gpio_init_count = 0;
    for (i = 0; i < 32; i++) {
        g_fake_gpio_init_log[i].port = 0;
        g_fake_gpio_init_log[i].mode = 0;
        g_fake_gpio_init_log[i].pins = 0;
        g_fake_gpio_init_log[i].pull = 0;
    }
}

void crm_periph_clock_enable(int periph, int enable)
{
    if (enable && periph >= 0 && periph < 16) {
        g_fake_crm_enables[periph]++;
    }
}

void gpio_default_para_init(gpio_init_type *cfg)
{
    cfg->gpio_drive_strength = 0;
    cfg->gpio_out_type = 0;
    cfg->gpio_mode = 0;
    cfg->gpio_pins = 0;
    cfg->gpio_pull = 0;
}

void gpio_init(gpio_type *gpio, const gpio_init_type *cfg)
{
    int port = (int)(gpio - g_fake_gpio);
    if (g_fake_gpio_init_count < 32 && port >= 0 && port < 5) {
        gpio_init_record_t *r = &g_fake_gpio_init_log[g_fake_gpio_init_count++];
        r->port = port;
        r->mode = cfg->gpio_mode;
        r->pins = cfg->gpio_pins;
        r->pull = cfg->gpio_pull;
    }
}

void gpio_bits_reset(gpio_type *gpio, uint16_t pins)
{
    gpio->odt &= ~(uint32_t)pins;
}

void gpio_bits_set(gpio_type *gpio, uint16_t pins)
{
    gpio->odt |= (uint32_t)pins;
}

flag_status usart_flag_get(usart_type *usart, uint32_t flag)
{
    return (usart->sr & flag) ? SET : RESET;
}

void usart_flag_clear(usart_type *usart, uint32_t flag)
{
    /* 只清除错误类标志；RDBF/TDBE 由读写数据自动维护 */
    if (flag == USART_ROERR_FLAG || flag == USART_FERR_FLAG ||
        flag == USART_NERR_FLAG) {
        usart->sr &= ~flag;
    }
}

uint16_t usart_data_receive(usart_type *usart)
{
    usart->sr &= ~USART_RDBF_FLAG;
    return (uint16_t)(usart->dt & 0xFFu);
}

void usart_data_transmit(usart_type *usart, uint16_t data)
{
    usart->dt = (uint32_t)(data & 0xFFu);
    usart->sr &= ~USART_TDBE_FLAG; /* 数据入寄存器 -> 忙 */
}

void usart_interrupt_enable(usart_type *usart, uint32_t int_id, int enable)
{
    (void)usart;
    if (enable && g_fake_usart_int_count < 8) {
        g_fake_usart_int_enables[g_fake_usart_int_count++] = (int)int_id;
    }
}

void nvic_irq_enable(int irqn, uint32_t preempt, uint32_t sub)
{
    if (g_fake_nvic_count < 8) {
        g_fake_nvic_enables[g_fake_nvic_count * 3 + 0] = irqn;
        g_fake_nvic_enables[g_fake_nvic_count * 3 + 1] = (int)preempt;
        g_fake_nvic_enables[g_fake_nvic_count * 3 + 2] = (int)sub;
        g_fake_nvic_count++;
    }
}
