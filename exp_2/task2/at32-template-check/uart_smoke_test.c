#include "at32f403a_407.h"

static void uart_write(const char *message)
{
    while (*message != '\0')
    {
        while (usart_flag_get(USART1, USART_TDBE_FLAG) == RESET)
        {
        }
        usart_data_transmit(USART1, (uint8_t)*message++);
    }
    while (usart_flag_get(USART1, USART_TDC_FLAG) == RESET)
    {
    }
}

int main(void)
{
    gpio_init_type transmit_pin;

    system_core_clock_update();
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_USART1_PERIPH_CLOCK, TRUE);

    gpio_default_para_init(&transmit_pin);
    transmit_pin.gpio_pins = GPIO_PINS_9;
    transmit_pin.gpio_mode = GPIO_MODE_MUX;
    transmit_pin.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    transmit_pin.gpio_pull = GPIO_PULL_NONE;
    transmit_pin.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio_init(GPIOA, &transmit_pin);

    usart_init(USART1, 115200, USART_DATA_8BITS, USART_STOP_1_BIT);
    usart_transmitter_enable(USART1, TRUE);
    usart_enable(USART1, TRUE);

    uart_write("TASK2 UART SMOKE TEST: Hello World\r\n");
    SysTick->LOAD = system_core_clock - 1U;
    SysTick->VAL = 0U;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;

    while (1)
    {
        while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0U)
        {
        }
        uart_write("TASK2 UART SMOKE TEST: alive\r\n");
    }
}
