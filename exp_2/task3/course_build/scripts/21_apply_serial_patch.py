#!/usr/bin/env python3
"""Apply the minimal USART1 PA9/PA10 console retarget in the serial tree.

Only three course source files are changed:
  * device/.../include/at32f403a_407_board.h
  * device/.../src/at32f403a_407_board.c
  * vendor/.../demo/led_demo/main.c

Every file must match its original course SHA-256 before the edit.  The
original course attachments and ~/ohos are never written.
"""
from __future__ import annotations

import hashlib
import re
import sys
from pathlib import Path

ROOT = Path("/home/chest/ohos-task3-serial")
BOARD_H = ROOT / "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
BOARD_C = ROOT / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
LED_MAIN = ROOT / "vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/main.c"

EXPECTED = {
    BOARD_H: "554e660c67870700c5ea9a9a482627c1f3b1f5329610ee65dacdafae9f2ac5d5",
    BOARD_C: "c7af40edeb6fab73817799040a5e8749f6a9d784401c708d0965d5a888e0b948",
    LED_MAIN: "16f9f7200b63229255e03678308e8854c05294b32c4dea9385b002210cef57f1",
}

OLD_BOARD_H = (
    "/**************** define print uart ******************/\r\n"
    "// #define PRINT_UART                       USART2\r\n"
    "// #define PRINT_UART_CRM_CLK               CRM_USART2_PERIPH_CLOCK\r\n"
    "// #define PRINT_UART_TX_PIN                GPIO_PINS_5\r\n"
    "// #define PRINT_UART_TX_GPIO               GPIOD\r\n"
    "// #define PRINT_UART_TX_GPIO_CRM_CLK       CRM_GPIOD_PERIPH_CLOCK\r\n"
    "#define PRINT_UART USART2\r\n"
    "#define PRINT_UART_CRM_CLK CRM_USART2_PERIPH_CLOCK\r\n"
    "#define PRINT_UART_TX_PIN GPIO_PINS_5\r\n"
    "#define PRINT_UART_RX_PIN GPIO_PINS_6\r\n"
    "#define PRINT_UART_GPIO GPIOD\r\n"
    "#define PRINT_UART_TX_GPIO_CRM_CLK CRM_GPIOD_PERIPH_CLOCK\r\n"
    "#define DMA_CH_RX DMA1_CHANNEL6\r\n"
    "#define DMA_CH_TX DMA1_CHANNEL7\r\n"
    "#define USART2_RECV_CALLBACK 0                          // 1开启回显\r\n"
    "#if USART2_RECV_CALLBACK                                // 需要自己实现  void Usart2_on_recv(char *data,uint32_t len){ printf(\"recv: %s\\r\\n\", data);}\r\n"
    "  extern void Usart2_on_recv(char *data, uint32_t len); // 回调函数   处理接收到的数据\r\n"
    "#endif"
)

NEW_BOARD_H = (
    "/**************** define print uart ******************/\r\n"
    "/* task3 serial build: onboard CH340 is wired to USART1 PA9/PA10.\r\n"
    " * Use the USART1 default pin mapping; do not apply USART1_MUX (PB6/PB7).\r\n"
    " * The original course console was USART2 PD5/PD6 + DMA1.\r\n"
    " */\r\n"
    "#define PRINT_UART USART1\r\n"
    "#define PRINT_UART_CRM_CLK CRM_USART1_PERIPH_CLOCK\r\n"
    "#define PRINT_UART_TX_PIN GPIO_PINS_9\r\n"
    "#define PRINT_UART_RX_PIN GPIO_PINS_10\r\n"
    "#define PRINT_UART_GPIO GPIOA\r\n"
    "#define PRINT_UART_TX_GPIO_CRM_CLK CRM_GPIOA_PERIPH_CLOCK\r\n"
    "#define PRINT_UART_BAUDRATE 115200\r\n"
    "#define USART2_RECV_CALLBACK 0                          // 1开启回显（本构建不初始化 USART2）\r\n"
    "#if USART2_RECV_CALLBACK                                // 需要自己实现  void Usart2_on_recv(char *data,uint32_t len){ printf(\"recv: %s\\r\\n\", data);}\r\n"
    "  extern void Usart2_on_recv(char *data, uint32_t len); // 回调函数   处理接收到的数据\r\n"
    "#endif"
)

NEW_BOARD_C = (
    "/**\r\n"
    " * @brief  retargets the c library printf function to USART1 (PA9/PA10).\r\n"
    " * @param  ch: character to send\r\n"
    " * @retval the character\r\n"
    " */\r\n"
    "void Usart1_send_byte(uint8_t data);\r\n"
    "PUTCHAR_PROTOTYPE\r\n"
    "{\r\n"
    "  Usart1_send_byte((uint8_t)(ch));\r\n"
    "  return ch;\r\n"
    "}\r\n"
    "\r\n"
    "/**\r\n"
    " * @brief  initialize USART1 PA9/PA10 for printf at 115200 8N1.\r\n"
    " * @param  baudrate: uart baudrate\r\n"
    " * @retval none\r\n"
    " */\r\n"
    "void uart_print_init(uint32_t baudrate)\r\n"
    "{\r\n"
    "  gpio_init_type gpio_init_struct;\r\n"
    "\r\n"
    "  /* enable USART1 and GPIOA clocks */\r\n"
    "  crm_periph_clock_enable(PRINT_UART_CRM_CLK, AT_TRUE);\r\n"
    "  crm_periph_clock_enable(PRINT_UART_TX_GPIO_CRM_CLK, AT_TRUE);\r\n"
    "\r\n"
    "  /* clear any USART1 state left by the ROM/ISP bootloader */\r\n"
    "  usart_reset(PRINT_UART);\r\n"
    "\r\n"
    "  /* PA9 = USART1_TX, PA10 = USART1_RX; default mux, no remap */\r\n"
    "  gpio_default_para_init(&gpio_init_struct);\r\n"
    "  gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;\r\n"
    "  gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;\r\n"
    "  gpio_init_struct.gpio_mode = GPIO_MODE_MUX;\r\n"
    "  gpio_init_struct.gpio_pins = PRINT_UART_TX_PIN | PRINT_UART_RX_PIN;\r\n"
    "  gpio_init_struct.gpio_pull = GPIO_PULL_NONE;\r\n"
    "  gpio_init(PRINT_UART_GPIO, &gpio_init_struct);\r\n"
    "\r\n"
    "  /* 115200, 8 data bits, 1 stop bit, no parity, no flow control */\r\n"
    "  usart_init(PRINT_UART, baudrate, USART_DATA_8BITS, USART_STOP_1_BIT);\r\n"
    "  usart_hardware_flow_control_set(PRINT_UART, USART_HARDWARE_FLOW_NONE);\r\n"
    "  usart_parity_selection_config(PRINT_UART, USART_PARITY_NONE);\r\n"
    "  usart_transmitter_enable(PRINT_UART, TRUE);\r\n"
    "  usart_receiver_enable(PRINT_UART, TRUE);\r\n"
    "  usart_enable(PRINT_UART, TRUE);\r\n"
    "}\r\n"
    "\r\n"
    "/**\r\n"
    " * @brief  send one byte on USART1 using polling.\r\n"
    " * @param  data: byte to send\r\n"
    " * @retval none\r\n"
    " */\r\n"
    "void Usart1_send_byte(uint8_t data)\r\n"
    "{\r\n"
    "  while (usart_flag_get(PRINT_UART, USART_TDBE_FLAG) == RESET)\r\n"
    "    ;\r\n"
    "  usart_data_transmit(PRINT_UART, data);\r\n"
    "}\r\n"
)

BOARD_C_START = (
    "/**\r\n"
    " * @brief  retargets the c library printf function to the usart.\r\n"
)
BOARD_C_END = (
    "void Usart2_send_byte(uint8_t data)\r\n"
    "{\r\n"
    "  Usart2_send_data(&data, 1);\r\n"
    "}\r\n"
)


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def replace_once(text: str, old: str, new: str, label: str) -> str:
    count = text.count(old)
    if count != 1:
        raise SystemExit(f"refusing: {label}: expected 1 match, found {count}")
    return text.replace(old, new, 1)


def main() -> int:
    for path, expected in EXPECTED.items():
        if not path.is_file():
            raise SystemExit(f"missing input: {path}")
        actual = sha256(path)
        if actual != expected:
            raise SystemExit(f"refusing: unexpected original hash for {path}: {actual}")

    # board.h keeps the course CRLF line endings.
    raw = BOARD_H.read_bytes()
    text = raw.decode("utf-8")
    text = replace_once(text, OLD_BOARD_H, NEW_BOARD_H, "board.h USART2 block")
    BOARD_H.write_bytes(text.encode("utf-8"))

    # board.c: replace only the USART2 retarget/init/DMA section.
    raw = BOARD_C.read_bytes()
    text = raw.decode("utf-8")
    pattern = re.escape(BOARD_C_START) + r".*?" + re.escape(BOARD_C_END)
    matches = re.findall(pattern, text, flags=re.DOTALL)
    if len(matches) != 1:
        raise SystemExit(f"refusing: board.c section matches={len(matches)}")
    text = re.sub(pattern, lambda _: NEW_BOARD_C, text, count=1, flags=re.DOTALL)
    BOARD_C.write_bytes(text.encode("utf-8"))

    # LED application: add a boot banner and use CRLF for the periodic lines.
    raw = LED_MAIN.read_bytes()
    text = raw.decode("utf-8")
    text = replace_once(
        text,
        "static void MainEntry(void)\n{\n    // bsp init\n",
        (
            "static void MainEntry(void)\n"
            "{\n"
            "    printf(\"course_led_serial boot\\r\\n\");\n"
            "    printf(\"uart=USART1 PA9/PA10 115200 8N1\\r\\n\");\n"
            "    // bsp init\n"
        ),
        "led main boot banner",
    )
    text = replace_once(text, 'printf("led on\\n");', 'printf("led on\\r\\n");', "led on line")
    text = replace_once(text, 'printf("led off\\n");', 'printf("led off\\r\\n");', "led off line")
    LED_MAIN.write_bytes(text.encode("utf-8"))

    print("SERIAL_PATCH_APPLIED")
    for path in EXPECTED:
        print(f"{sha256(path)}  {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
