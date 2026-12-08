#!/usr/bin/env python3
"""Apply the two verified platform fixes to the isolated task-6 tree.

1. LiteOS-M heap size: derive it from the linker __heap_start/__heap_end
   symbols instead of the fixed 200 KiB value (the verified one-line fix from
   task 3).
2. printf console: USART1 PA9/PA10 at 115200 8N1, polling TX only.  PA10 is
   configured as an input and the USART receiver is disabled; it is never
   configured as an output.

The script is idempotent and refuses to touch a file whose original content is
not the expected course-package content.
"""
import argparse
import hashlib
import re
import sys
from pathlib import Path

HEAP_ORIGINAL = b"#define LOSCFG_SYS_HEAP_SIZE                                200*1024"
HEAP_FIXED = (
    b"#define LOSCFG_SYS_HEAP_SIZE                                "
    b"((UINTPTR)(&__heap_end) - (UINTPTR)(&__heap_start))"
)

BOARD_H_NEW = (
    "#define PRINT_UART USART1\r\n"
    "#define PRINT_UART_CRM_CLK CRM_USART1_PERIPH_CLOCK\r\n"
    "#define PRINT_UART_TX_PIN GPIO_PINS_9\r\n"
    "#define PRINT_UART_RX_PIN GPIO_PINS_10\r\n"
    "#define PRINT_UART_GPIO GPIOA\r\n"
    "#define PRINT_UART_TX_GPIO_CRM_CLK CRM_GPIOA_PERIPH_CLOCK\r\n"
    "#define PRINT_UART_BAUDRATE 115200\r\n"
    "#define USART2_RECV_CALLBACK 0                          "
    "// 1开启回显（本构建不初始化 USART2）\r\n"
).encode("utf-8")

BOARD_C_NEW = """/**
 * @brief  retargets the C library printf function to USART1 (PA9/PA10).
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

  /* PA9 = USART1_TX, alternate-function push-pull output. */
  gpio_default_para_init(&gpio_init_struct);
  gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
  gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
  gpio_init_struct.gpio_mode = GPIO_MODE_MUX;
  gpio_init_struct.gpio_pins = PRINT_UART_TX_PIN;
  gpio_init_struct.gpio_pull = GPIO_PULL_NONE;
  gpio_init(PRINT_UART_GPIO, &gpio_init_struct);

  /* PA10 = USART1_RX, input only.  The log path does not use RX and the
   * receiver is left disabled; this pin must never be configured as output. */
  gpio_default_para_init(&gpio_init_struct);
  gpio_init_struct.gpio_mode = GPIO_MODE_INPUT;
  gpio_init_struct.gpio_pins = PRINT_UART_RX_PIN;
  gpio_init_struct.gpio_pull = GPIO_PULL_UP;
  gpio_init(PRINT_UART_GPIO, &gpio_init_struct);

  /* 115200, 8 data bits, 1 stop bit, no parity, no flow control */
  usart_init(PRINT_UART, baudrate, USART_DATA_8BITS, USART_STOP_1_BIT);
  usart_hardware_flow_control_set(PRINT_UART, USART_HARDWARE_FLOW_NONE);
  usart_parity_selection_config(PRINT_UART, USART_PARITY_NONE);
  usart_transmitter_enable(PRINT_UART, TRUE);
  usart_receiver_enable(PRINT_UART, FALSE);
  usart_enable(PRINT_UART, AT_TRUE);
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

""".replace("\n", "\r\n").encode("utf-8")


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def write_if_changed(path, data, log):
    old = path.read_bytes()
    if old == data:
        log(f"unchanged {path}")
        return
    log(f"write {path}")
    log(f"  before sha256 {sha256_bytes(old)}")
    log(f"  after  sha256 {sha256_bytes(data)}")
    path.write_bytes(data)


def fix_heap(root, log):
    path = root / "device/soc/artery/at32f4xx/liteos_m/include/target_config.h"
    data = path.read_bytes()
    if HEAP_FIXED in data:
        log(f"heap fix already present: {path}")
        return
    count = data.count(HEAP_ORIGINAL)
    if count != 1:
        raise SystemExit(f"expected one heap-size line in {path}, found {count}")
    data = data.replace(HEAP_ORIGINAL, HEAP_FIXED, 1)
    write_if_changed(path, data, log)


def fix_board_h(root, log):
    path = root / "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
    data = path.read_bytes()
    if b"#define PRINT_UART USART1" in data:
        log(f"UART board.h fix already present: {path}")
        return
    start = data.find(b"#define PRINT_UART USART2")
    if start < 0 or data.find(b"#define PRINT_UART USART2", start + 1) >= 0:
        raise SystemExit(f"unexpected PRINT_UART defines in {path}")
    end_marker = b"#define USART2_RECV_CALLBACK 0"
    end = data.find(end_marker, start)
    if end < 0:
        raise SystemExit(f"USART2_RECV_CALLBACK marker missing in {path}")
    line_end = data.find(b"\n", end)
    if line_end < 0:
        raise SystemExit(f"unterminated callback line in {path}")
    old = data[start:line_end + 1]
    for required in (b"PRINT_UART_TX_PIN GPIO_PINS_5", b"DMA_CH_RX", b"PRINT_UART_GPIO GPIOD"):
        if required not in old:
            raise SystemExit(f"board.h replaced block missing {required!r}")
    data = data[:start] + BOARD_H_NEW + data[line_end + 1:]
    write_if_changed(path, data, log)


def fix_board_c(root, log):
    path = root / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
    data = path.read_bytes()
    if b"void Usart1_send_byte(uint8_t data)" in data:
        log(f"UART board.c fix already present: {path}")
        return
    declaration = data.find(b"void Usart2_send_byte(uint8_t data);")
    if declaration < 0 or data.find(b"void Usart2_send_byte(uint8_t data);", declaration + 1) >= 0:
        raise SystemExit(f"unexpected Usart2_send_byte declaration in {path}")
    start = declaration
    old_comment = data.rfind(b"/**", 0, declaration)
    if old_comment >= 0 and b"retargets the c library printf function" in data[old_comment:declaration]:
        start = old_comment
    brief = data.find(b" * @brief  board initialize interface init led and button", start)
    if brief < 0:
        raise SystemExit(f"board-init marker missing in {path}")
    end = data.rfind(b"/**", start, brief)
    if end < 0:
        raise SystemExit(f"board-init comment start missing in {path}")
    old = data[start:end]
    for required in (b"USART2_IRQHandler", b"dma_channel_enable(DMA_CH_RX", b"uart_print_init"):
        if required not in old:
            raise SystemExit(f"board.c replaced block missing {required!r}")
    data = data[:start] + BOARD_C_NEW + data[end:]
    write_if_changed(path, data, log)


def summary(root, log):
    board_h = (root / "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h").read_text(
        encoding="utf-8"
    )
    board_c = (root / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c").read_text(
        encoding="utf-8"
    )
    target = (root / "device/soc/artery/at32f4xx/liteos_m/include/target_config.h").read_text(
        encoding="utf-8"
    )
    log("=== resulting lines ===")
    for line in target.splitlines():
        if "LOSCFG_SYS_HEAP_SIZE" in line:
            log(line)
    for line in board_h.splitlines():
        if re.search(r"PRINT_UART|USART2_RECV_CALLBACK", line):
            log(line)
    for marker in ("void uart_print_init", "void Usart1_send_byte", "gpio_init_struct.gpio_mode = GPIO_MODE_INPUT",
                   "usart_receiver_enable(PRINT_UART, FALSE)", "usart_init(PRINT_UART"):
        found = [i + 1 for i, line in enumerate(board_c.splitlines()) if marker in line]
        log(f"board.c marker {marker!r}: lines {found}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default="/home/chest/ohos-task6-course")
    parser.add_argument(
        "--log", default="/mnt/e/project_jetsonSmartCar/exp_3/task6/logs/02_platform_fixes.log"
    )
    args = parser.parse_args()

    root = Path(args.root)
    if not (root / "device/soc/artery/at32f4xx/liteos_m/include/target_config.h").exists():
        raise SystemExit(f"not an isolated task-6 tree: {root}")

    log_path = Path(args.log)
    log_path.parent.mkdir(parents=True, exist_ok=True)
    lines = []

    def log(message):
        print(message)
        lines.append(message)

    log(f"root={root}")
    fix_heap(root, log)
    fix_board_h(root, log)
    fix_board_c(root, log)
    summary(root, log)
    log_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"LOG={log_path}")


if __name__ == "__main__":
    main()
