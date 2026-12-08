#!/usr/bin/env python3
"""Move the course task4 printf console from USART2 PD5/PD6 to USART1 PA9/PA10.

Scope: logging only.  The motor/encoder sources are untouched.

The course BSP file uses CRLF; all replacements below are byte-level and keep
CRLF so the generated unified diff only describes the intended code change.
"""
import difflib
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BOARD_C = ROOT / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
BOARD_H = ROOT / "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
BACKUP = Path(__file__).resolve().parent / "orig"

HEADER_START = b"/**************** define print uart ******************/"
HEADER_END = b"/******************* define button *******************/"

C_START = b"void Usart2_send_byte(uint8_t data);"
C_END = b"/**\r\n * @brief  board initialize interface init led and button\r\n"

NEW_HEADER = b"""\
/**************** define print uart ******************/
/* Task4 log console: USART1 default pins PA9(TX) / PA10(RX), 115200 8N1.
 * TX is synchronous polling in fputc(); no DMA and no USART interrupt. */
#define PRINT_UART USART1
#define PRINT_UART_CRM_CLK CRM_USART1_PERIPH_CLOCK
#define PRINT_UART_TX_PIN GPIO_PINS_9
#define PRINT_UART_RX_PIN GPIO_PINS_10
#define PRINT_UART_GPIO GPIOA
#define PRINT_UART_TX_GPIO_CRM_CLK CRM_GPIOA_PERIPH_CLOCK
#define PRINT_UART_RX_GPIO_CRM_CLK CRM_GPIOA_PERIPH_CLOCK

/* Legacy compile-time echo switch kept for main.c; echo stays disabled. */
#define USART2_RECV_CALLBACK 0
#if USART2_RECV_CALLBACK
  extern void Usart2_on_recv(char *data, uint32_t len);
#endif

""".replace(b"\n", b"\r\n")

NEW_C = b"""\
PUTCHAR_PROTOTYPE
{
  /* Synchronous TX: wait for the data register, write one byte, wait for the
   * shift register to drain.  No DMA request and no interrupt is involved. */
  while (usart_flag_get(PRINT_UART, USART_TDBE_FLAG) == RESET)
  {
  }
  usart_data_transmit(PRINT_UART, (uint16_t)(ch & 0xFF));
  while (usart_flag_get(PRINT_UART, USART_TDC_FLAG) == RESET)
  {
  }
  return ch;
}

/**
 * @brief  initialize the USART1 log console on PA9(TX) / PA10(RX), 8N1.
 * @param  baudrate: 115200 for the on-board CH340 (COM9) path.
 * @retval none
 *
 * The course board wires its CH340 to USART1 PA9/PA10, while older samples
 * used a PD5/PD6 remap.  USART1_MUX is explicitly disabled so the default
 * PA9/PA10 pins stay selected.  Only PA9 is driven as USART TX (MUX,
 * push-pull); PA10 stays a high-impedance input so it cannot contend with
 * the CH340 TX line.  The USART receiver and all RX interrupts stay off.
 * Logging is synchronous polled TX: no DMA channel and no USART interrupt.
 */
void uart_print_init(uint32_t baudrate)
{
  gpio_init_type gpio_init_struct;

  /* USART1 is on APB2; TX and RX both live on GPIOA. */
  crm_periph_clock_enable(PRINT_UART_CRM_CLK, AT_TRUE);
  crm_periph_clock_enable(PRINT_UART_TX_GPIO_CRM_CLK, AT_TRUE);
  crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);

  /* USART1_MUX would move TX/RX to PB6/PB7; clear it for PA9/PA10. */
  gpio_pin_remap_config(USART1_MUX, AT_FALSE);

  gpio_default_para_init(&gpio_init_struct);

  /* PA9: USART1 TX, push-pull alternate function. */
  gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
  gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
  gpio_init_struct.gpio_mode = GPIO_MODE_MUX;
  gpio_init_struct.gpio_pins = PRINT_UART_TX_PIN;
  gpio_init_struct.gpio_pull = GPIO_PULL_NONE;
  gpio_init(PRINT_UART_GPIO, &gpio_init_struct);

  /* PA10: CH340 TX -> MCU RX.  Keep it a high-impedance input; never drive
   * this pin, otherwise it would contend with the CH340 output. */
  gpio_init_struct.gpio_mode = GPIO_MODE_INPUT;
  gpio_init_struct.gpio_pins = PRINT_UART_RX_PIN;
  gpio_init_struct.gpio_pull = GPIO_PULL_NONE;
  gpio_init(PRINT_UART_GPIO, &gpio_init_struct);

  usart_init(PRINT_UART, baudrate, USART_DATA_8BITS, USART_STOP_1_BIT);
  usart_parity_selection_config(PRINT_UART, USART_PARITY_NONE);
  usart_hardware_flow_control_set(PRINT_UART, USART_HARDWARE_FLOW_NONE);
  usart_transmitter_enable(PRINT_UART, AT_TRUE);
  usart_receiver_enable(PRINT_UART, AT_FALSE);
  usart_enable(PRINT_UART, AT_TRUE);
}

""".replace(b"\n", b"\r\n")


def replace_once(source, start, end, replacement, label):
    first = source.find(start)
    if first < 0:
        raise SystemExit("start marker not found: " + label)
    if source.find(start, first + 1) >= 0:
        raise SystemExit("start marker not unique: " + label)
    last = source.find(end, first + len(start))
    if last < 0:
        raise SystemExit("end marker not found: " + label)
    return source[:first] + replacement + source[last:]


def write_unified(orig, new, rel, out):
    old_lines = orig.decode("utf-8").splitlines()
    new_lines = new.decode("utf-8").splitlines()
    diff = difflib.unified_diff(
        old_lines, new_lines,
        fromfile="a/" + rel, tofile="b/" + rel, lineterm="")
    out.write_text("\n".join(diff) + "\n", encoding="utf-8")


def main():
    if not BOARD_C.is_file() or not BOARD_H.is_file():
        raise SystemExit("isolated workspace not found under " + str(ROOT))
    if "ohos-task4-serial" not in str(ROOT):
        raise SystemExit("refusing to edit unexpected tree: " + str(ROOT))

    BACKUP.mkdir(parents=True, exist_ok=True)
    for path in (BOARD_C, BOARD_H):
        backup = BACKUP / path.name
        if not backup.exists():
            shutil.copy2(path, backup)

    c_old = BOARD_C.read_bytes()
    h_old = BOARD_H.read_bytes()
    if b"PRINT_UART USART1" in h_old or b"USART_TDC_FLAG" in c_old:
        print("already patched")
        return 0

    h_new = replace_once(h_old, HEADER_START, HEADER_END, NEW_HEADER, "header")
    c_new = replace_once(c_old, C_START, C_END, NEW_C, "board.c")
    BOARD_H.write_bytes(h_new)
    BOARD_C.write_bytes(c_new)

    write_unified(h_old, h_new,
                  "device/soc/artery/at32f4xx/liteos_m/include/"
                  "at32f403a_407_board.h",
                  Path(__file__).resolve().parent / "usart1_log_path.patch")
    write_unified(c_old, c_new,
                  "device/soc/artery/at32f4xx/liteos_m/src/"
                  "at32f403a_407_board.c",
                  Path(__file__).resolve().parent / "usart1_log_path_c.patch")

    print("patched:", BOARD_H)
    print("patched:", BOARD_C)
    print("backup dir:", BACKUP)
    return 0


if __name__ == "__main__":
    sys.exit(main())
