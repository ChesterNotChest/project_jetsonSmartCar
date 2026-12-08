/**
 **************************************************************************
 * @file     at32f403a_407_board.c
 * @version  v2.0.7
 * @date     2022-02-11
 * @brief    set of firmware functions to manage leds and push-button.
 *           initialize delay function.
 **************************************************************************
 *                       Copyright notice & Disclaimer
 *
 * The software Board Support Package (BSP) that is made available to
 * download from Artery official website is the copyrighted work of Artery.
 * Artery authorizes customers to use, copy, and distribute the BSP
 * software and its related documentation for the purpose of design and
 * development in conjunction with Artery microcontrollers. Use of the
 * software is governed by this copyright notice and the following disclaimer.
 *
 * THIS SOFTWARE IS PROVIDED ON "AS IS" BASIS WITHOUT WARRANTIES,
 * GUARANTEES OR REPRESENTATIONS OF ANY KIND. ARTERY EXPRESSLY DISCLAIMS,
 * TO THE FULLEST EXTENT PERMITTED BY LAW, ALL EXPRESS, IMPLIED OR
 * STATUTORY OR OTHER WARRANTIES, GUARANTEES OR REPRESENTATIONS,
 * INCLUDING BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE, OR NON-INFRINGEMENT.
 *
 **************************************************************************
 */

#include "at32f403a_407_board.h"

/** @addtogroup AT32F403A_407_board
 * @{
 */

/** @defgroup BOARD
 * @brief onboard periph driver
 * @{
 */

/* delay macros */
#define STEP_DELAY_MS 50

/* at-start led resouce array */
gpio_type *led_gpio_port[LED_NUM] = {LED2_GPIO, LED3_GPIO, LED4_GPIO};
uint16_t led_gpio_pin[LED_NUM] = {LED2_PIN, LED3_PIN, LED4_PIN};
crm_periph_clock_type led_gpio_crm_clk[LED_NUM] = {LED2_GPIO_CRM_CLK, LED3_GPIO_CRM_CLK, LED4_GPIO_CRM_CLK};

/* delay variable */
static __IO uint32_t fac_us;
static __IO uint32_t fac_ms;
static __IO uint32_t dwt_fac_us;
static __IO uint32_t dwt_fac_ms;
/* support printf function, usemicrolib is unnecessary */
#if (__ARMCC_VERSION > 6000000)
__asm(".global __use_no_semihosting\n\t");
void _sys_exit(int x)
{
  x = x;
}
/* __use_no_semihosting was requested, but _ttywrch was */
void _ttywrch(int ch)
{
  ch = ch;
}
FILE __stdout;
#else
#ifdef __CC_ARM
#pragma import(__use_no_semihosting)
struct __FILE
{
  int handle;
};
FILE __stdout;
void _sys_exit(int x)
{
  x = x;
}
/* __use_no_semihosting was requested, but _ttywrch was */
void _ttywrch(int ch)
{
  ch = ch;
}
#endif
#endif

#if defined(__GNUC__) && defined(__clang__)
#define PUTCHAR_PROTOTYPE int __io_putchar(int ch)
#else
#define PUTCHAR_PROTOTYPE int fputc(int ch, FILE *f)
#endif

/**
 * @brief  retargets the c library printf function to USART1 (PA9/PA10).
 * @param  ch: character to send
 * @retval the character
 */
void Usart1_send_byte(uint8_t data);
PUTCHAR_PROTOTYPE
{
  Usart1_send_byte((uint8_t)(ch));
  return ch;
}

/**
 * @brief  initialize USART1 PA9/PA10 for printf at 115200 8N1.
 * @param  baudrate: uart baudrate
 * @retval none
 */
void uart_print_init(uint32_t baudrate)
{
  gpio_init_type gpio_init_struct;

  /* enable USART1 and GPIOA clocks */
  crm_periph_clock_enable(PRINT_UART_CRM_CLK, AT_TRUE);
  crm_periph_clock_enable(PRINT_UART_TX_GPIO_CRM_CLK, AT_TRUE);

  /* clear any USART1 state left by the ROM/ISP bootloader */
  usart_reset(PRINT_UART);

  /* Official AT32 USART console pattern: configure only TX as MUX push-pull.
   * PA10/USART1_RX is left in its reset input state and the receiver is
   * disabled; this firmware only sends status logs and does not need RX.
   * Reference: 附件_legacy/.../at32f403a_407/liteos_m/src/at32f403a_407_board.c
   *            uart_print_init() (official support package).
   */
  gpio_default_para_init(&gpio_init_struct);
  gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
  gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
  gpio_init_struct.gpio_mode = GPIO_MODE_MUX;
  gpio_init_struct.gpio_pins = PRINT_UART_TX_PIN;
  gpio_init_struct.gpio_pull = GPIO_PULL_NONE;
  gpio_init(PRINT_UART_GPIO, &gpio_init_struct);

  /* 115200, 8 data bits, 1 stop bit, no parity, no flow control */
  usart_init(PRINT_UART, baudrate, USART_DATA_8BITS, USART_STOP_1_BIT);
  usart_hardware_flow_control_set(PRINT_UART, USART_HARDWARE_FLOW_NONE);
  usart_parity_selection_config(PRINT_UART, USART_PARITY_NONE);
  usart_transmitter_enable(PRINT_UART, TRUE);
  usart_receiver_enable(PRINT_UART, FALSE);
  usart_enable(PRINT_UART, TRUE);
}

/**
 * @brief  send one byte on USART1 using polling.
 * @param  data: byte to send
 * @retval none
 */
void Usart1_send_byte(uint8_t data)
{
  while (usart_flag_get(PRINT_UART, USART_TDBE_FLAG) == RESET)
    ;
  usart_data_transmit(PRINT_UART, data);
}
/**
 * @brief  board initialize interface init led and button
 * @param  none
 * @retval none
 */
void at32_board_init()
{
  /* initialize delay function */
  delay_init();

  dwt_delay_init();
  /* configure led in at_start_board */
  // at32_led_init(LED2);
  // at32_led_init(LED3);
  // at32_led_init(LED4);
  // at32_led_on(LED2);
  // at32_led_off(LED3);
  // at32_led_off(LED4);

  /* configure button in at_start board */
  // at32_button_init();
}

/**
 * @brief  configure button gpio
 * @param  button: specifies the button to be configured.
 * @retval none
 */
void at32_button_init(void)
{
  gpio_init_type gpio_init_struct;

  /* enable the button clock */
  crm_periph_clock_enable(USER_BUTTON_CRM_CLK, AT_TRUE);

  /* set default parameter */
  gpio_default_para_init(&gpio_init_struct);

  /* configure button pin as input with pull-up/pull-down */
  gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
  gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
  gpio_init_struct.gpio_mode = GPIO_MODE_INPUT;
  gpio_init_struct.gpio_pins = USER_BUTTON_PIN;
  gpio_init_struct.gpio_pull = GPIO_PULL_DOWN;
  gpio_init(USER_BUTTON_PORT, &gpio_init_struct);
}

/**
 * @brief  returns the selected button state
 * @param  none
 * @retval the button gpio pin value
 */
uint8_t at32_button_state(void)
{
  return gpio_input_data_bit_read(USER_BUTTON_PORT, USER_BUTTON_PIN);
}

/**
 * @brief  returns which button have press down
 * @param  none
 * @retval the button have press down
 */
button_type at32_button_press()
{
  static uint8_t pressed = 1;
  /* get button state in at_start board */
  if ((pressed == 1) && (at32_button_state() != RESET))
  {
    /* debounce */
    pressed = 0;
    delay_ms(10);
    if (at32_button_state() != RESET)
      return USER_BUTTON;
  }
  else if (at32_button_state() == RESET)
  {
    pressed = 1;
  }
  return NO_BUTTON;
}

/**
 * @brief  configure led gpio
 * @param  led: specifies the led to be configured.
 * @retval none
 */
void at32_led_init(led_type led)
{
  gpio_init_type gpio_init_struct;

  /* enable the led clock */
  crm_periph_clock_enable(led_gpio_crm_clk[led], AT_TRUE);

  /* set default parameter */
  gpio_default_para_init(&gpio_init_struct);

  /* configure the led gpio */
  gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
  gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
  gpio_init_struct.gpio_mode = GPIO_MODE_OUTPUT;
  gpio_init_struct.gpio_pins = led_gpio_pin[led];
  gpio_init_struct.gpio_pull = GPIO_PULL_NONE;
  gpio_init(led_gpio_port[led], &gpio_init_struct);
}

/**
 * @brief  turns selected led on.
 * @param  led: specifies the led to be set on.
 *   this parameter can be one of following parameters:
 *     @arg LED2
 *     @arg LED3
 *     @arg LED4
 * @retval none
 */
void at32_led_on(led_type led)
{
  if (led > (LED_NUM - 1))
    return;
  if (led_gpio_pin[led])
    led_gpio_port[led]->clr = led_gpio_pin[led];
}

/**
 * @brief  turns selected led off.
 * @param  led: specifies the led to be set off.
 *   this parameter can be one of following parameters:
 *     @arg LED2
 *     @arg LED3
 *     @arg LED4
 * @retval none
 */
void at32_led_off(led_type led)
{
  if (led > (LED_NUM - 1))
    return;
  if (led_gpio_pin[led])
    led_gpio_port[led]->scr = led_gpio_pin[led];
}

/**
 * @brief  turns selected led tooggle.
 * @param  led: specifies the led to be set off.
 *   this parameter can be one of following parameters:
 *     @arg LED2
 *     @arg LED3
 *     @arg LED4
 * @retval none
 */
void at32_led_toggle(led_type led)
{
  if (led > (LED_NUM - 1))
    return;
  if (led_gpio_pin[led])
    led_gpio_port[led]->odt ^= led_gpio_pin[led];
}

/**
 * @brief  initialize delay function
 * @param  none
 * @retval none
 */
void delay_init()
{
  /* configure systick */
  systick_clock_source_config(SYSTICK_CLOCK_SOURCE_AHBCLK_NODIV);
  fac_us = system_core_clock / (1000000U);
  // SysTick_Config();
  // fac_ms = fac_us * (1000U);
}

/**
 * @brief  inserts a delay time.
 * @param  nus: specifies the delay time length, in microsecond.
 * @retval none
 */
void delay_us(uint32_t nus)
{
  // fac_us = nus;
  // while (fac_us != 0U)
  // {
  //   /* code */
  // }
  uint32_t temp;
  SysTick->LOAD = 24 * nus;
  SysTick->VAL = 0X00;  // 清空计数器
  SysTick->CTRL = 0X01; // 使能，减到零是无动作，采用外部时钟源
  do
  {
    temp = SysTick->CTRL; // 读取当前倒计数值
  } while ((temp & 0x01) && (!(temp & (1 << 16)))); // 等待时间到达
  SysTick->CTRL = 0x00; // 关闭计数器
  SysTick->VAL = 0X00;  // 清空计数器
}

/**
 * @brief  inserts a delay time.
 * @param  nms: specifies the delay time length, in milliseconds.
 * @retval none
 */
void delay_ms(uint16_t nms)
{
  fac_us = nms * 1000;
  while (fac_us != 0U)
  {
    /* code */
  }
}

/**
 * @brief  inserts a delay time.
 * @param  sec: specifies the delay time, in seconds.
 * @retval none
 */
void delay_sec(uint16_t sec)
{
  fac_us = sec * 1000000;
  while (fac_us != 0U)
  {
    /* code */
  }
}
void delay_decrement(void)
{
  if (0U != fac_us)
  {
    fac_us--;
  }
}
/**
 * @brief  initialize dwt delay function
 * @param  none
 * @retval none
 */
void dwt_delay_init()
{
  crm_clocks_freq_type crm_clocks_freq_struct = {0};
  /* get system clock */
  crm_clocks_freq_get(&crm_clocks_freq_struct);

  /* configure dwt */
  dwt_fac_us = crm_clocks_freq_struct.sclk_freq / (1000000U);
  dwt_fac_ms = dwt_fac_us * (1000U);
}

/**
 * @brief  inserts a dwt delay time.
 * @param  nus: specifies the dwt delay time length, in microsecond.
 * @retval none
 */
void dwt_delay_us(uint32_t nus)
{
  /* Enable CoreDebug DEMCR bit24: TRCENA */
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  /* Clear CYCCNT */
  DWT->CYCCNT = 0x00;
  /* Enable DWT CTRL bit0: CYCCNTENA */
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  uint32_t temp = DWT->CYCCNT;
  while ((DWT->CYCCNT - temp) < nus * dwt_fac_us)
    ;

  /* Disable DWT CTRL bit0: CYCCNTENA */
  DWT->CTRL &= ~DWT_CTRL_CYCCNTENA_Msk;
  /* Clear CYCCNT */
  DWT->CYCCNT = 0x00;
  /* Disable CoreDebug DEMCR bit24: TRCENA */
  CoreDebug->DEMCR &= ~CoreDebug_DEMCR_TRCENA_Msk;
}

/**
 * @brief  inserts a dwt delay time.
 * @param  nms: 0x0000~0x45EF, specifies the dwt delay time length, in milliseconds.
 * @retval none
 */
void dwt_delay_ms(uint16_t nms)
{
  /* Enable CoreDebug DEMCR bit24: TRCENA */
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  /* Clear CYCCNT */
  DWT->CYCCNT = 0x00;
  /* Enable DWT CTRL bit0: CYCCNTENA */
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  uint32_t temp = DWT->CYCCNT;
  while ((DWT->CYCCNT - temp) < nms * dwt_fac_ms)
    ;

  /* Disable DWT CTRL bit0: CYCCNTENA */
  DWT->CTRL &= ~DWT_CTRL_CYCCNTENA_Msk;
  /* Clear CYCCNT */
  DWT->CYCCNT = 0x00;
  /* Disable CoreDebug DEMCR bit24: TRCENA */
  CoreDebug->DEMCR &= ~CoreDebug_DEMCR_TRCENA_Msk;
}

/**
 * @brief  inserts a dwt delay time.
 * @param  sec: specifies the dwt delay time, in seconds.
 * @retval none
 */
void dwt_delay_sec(uint16_t sec)
{
  uint16_t index;
  for (index = 0; index < sec; index++)
  {
    dwt_delay_ms(1000);
  }
}
