#!/usr/bin/env python3
"""v2 minimal fix: configure only USART1 TX (PA9); leave RX input, disabled.

This follows the official AT32 OpenHarmony support package's uart_print_init:
only PRINT_UART_TX_PIN is configured as MUX push-pull; no RX GPIO init and no
receiver enable.  It runs on the v1 serial tree's board.c only.
"""
from __future__ import annotations

import hashlib
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path("/home/chest/ohos-task3-serial-v2")
BOARD_C = ROOT / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
V1 = Path("/home/chest/ohos-task3-serial/device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c")
PATCH = Path(
    "/mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/patches/"
    "0003-uart1-tx-only-rx-input.patch"
)
EXPECTED_V1 = "4167742013cc6aed519a1a7fae2672e6e6313a86e1b6b44f5c82738e5d780160"

OLD = (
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
)

NEW = (
    "  /* Official AT32 USART console pattern: configure only TX as MUX push-pull.\r\n"
    "   * PA10/USART1_RX is left in its reset input state and the receiver is\r\n"
    "   * disabled; this firmware only sends status logs and does not need RX.\r\n"
    "   * Reference: 附件_legacy/.../at32f403a_407/liteos_m/src/at32f403a_407_board.c\r\n"
    "   *            uart_print_init() (official support package).\r\n"
    "   */\r\n"
    "  gpio_default_para_init(&gpio_init_struct);\r\n"
    "  gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;\r\n"
    "  gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;\r\n"
    "  gpio_init_struct.gpio_mode = GPIO_MODE_MUX;\r\n"
    "  gpio_init_struct.gpio_pins = PRINT_UART_TX_PIN;\r\n"
    "  gpio_init_struct.gpio_pull = GPIO_PULL_NONE;\r\n"
    "  gpio_init(PRINT_UART_GPIO, &gpio_init_struct);\r\n"
    "\r\n"
    "  /* 115200, 8 data bits, 1 stop bit, no parity, no flow control */\r\n"
    "  usart_init(PRINT_UART, baudrate, USART_DATA_8BITS, USART_STOP_1_BIT);\r\n"
    "  usart_hardware_flow_control_set(PRINT_UART, USART_HARDWARE_FLOW_NONE);\r\n"
    "  usart_parity_selection_config(PRINT_UART, USART_PARITY_NONE);\r\n"
    "  usart_transmitter_enable(PRINT_UART, TRUE);\r\n"
    "  usart_receiver_enable(PRINT_UART, FALSE);\r\n"
    "  usart_enable(PRINT_UART, TRUE);\r\n"
)


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    if sha256(BOARD_C) != EXPECTED_V1:
        raise SystemExit(f"refusing: v2 board.c is not the expected v1 state: {sha256(BOARD_C)}")
    text = BOARD_C.read_bytes().decode("utf-8")
    if text.count(OLD) != 1:
        raise SystemExit(f"refusing: expected one v1 TX+RX block, found {text.count(OLD)}")
    text = text.replace(OLD, NEW, 1)
    BOARD_C.write_bytes(text.encode("utf-8"))

    new_hash = sha256(BOARD_C)
    print(f"V2_BOARD_C_SHA256={new_hash}")

    # Incremental patch from v1 to v2, applied with `patch -p1` after patch 0002.
    completed = subprocess.run(
        [
            "diff",
            "-u",
            "--label",
            "a/device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c",
            "--label",
            "b/device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c",
            str(V1),
            str(BOARD_C),
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )
    if completed.returncode != 1:
        raise SystemExit(f"diff failed: rc={completed.returncode} {completed.stderr!r}")
    if PATCH.exists():
        raise SystemExit(f"refusing to overwrite existing patch: {PATCH}")
    PATCH.write_bytes(completed.stdout)

    # Dry-run on a fresh copy of v1 board.c.
    with tempfile.TemporaryDirectory(prefix="serial-v2-patch-check-") as temp_dir:
        root = Path(temp_dir)
        target = root / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(V1.read_bytes())
        tested = subprocess.run(
            ["patch", "-p1", "--dry-run", "-i", str(PATCH)],
            cwd=root,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        print(tested.stdout, end="")
        if tested.returncode != 0:
            raise SystemExit("v2 patch failed its dry-run against v1 board.c")

    print(f"V2_PATCH_OK={PATCH} ({PATCH.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
