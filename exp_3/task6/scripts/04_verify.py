#!/usr/bin/env python3
"""Static verification of the four task-6 firmware images.

Runs on the WSL side where the ARM binutils live.  It does not touch hardware.
For each product it checks the image header, required/forbidden symbols,
the task-3 heap-boundary fix, the USART1 PA9/PA10 log path, product-specific
sensor code, and expected log strings.
"""
import argparse
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path

HOME = Path.home()
TOOLS = HOME / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"
NM = TOOLS / "arm-none-eabi-nm"
OBJDUMP = TOOLS / "arm-none-eabi-objdump"
READELF = TOOLS / "arm-none-eabi-readelf"
SIZE = TOOLS / "arm-none-eabi-size"

DEFAULT_ROOT = HOME / "ohos-task6-course"
DEFAULT_DELIVERY = Path("/mnt/e/project_jetsonSmartCar/exp_3/task6")

COMMON_REQUIRED = [
    "main",
    "uart_print_init",
    "Usart1_send_byte",
    "fputc",
    "OsMemSystemInit",
    "LOS_MemInit",
]

PRODUCTS = {
    "course_light": {
        "required": ["light_init", "light_get_data", "sensor_adc_init", "sensor_adc_read"],
        "forbidden": [
            "gas_init", "gas_get_data", "pm25_init", "pm25_get_data",
            "bme280_init", "bme280_read", "i2c_config", "i2c_memory_read",
        ],
        "strings": [
            "course_light boot",
            "sensor=light adc=ADC2_CH5 PA5",
            "uart=USART1 PA9/PA10 115200 8N1",
            "light:%u%%",
        ],
    },
    "course_gas": {
        "required": ["gas_init", "gas_get_data", "sensor_adc_init", "sensor_adc_read"],
        "forbidden": [
            "light_init", "light_get_data", "pm25_init", "pm25_get_data",
            "bme280_init", "bme280_read", "i2c_config", "i2c_memory_read",
        ],
        "strings": [
            "course_gas boot",
            "sensor=gas adc=ADC2_CH4 PA4",
            "uart=USART1 PA9/PA10 115200 8N1",
            "gas_value:%u%%",
        ],
    },
    "course_pm25": {
        "required": [
            "pm25_init", "pm25_get_data", "sensor_adc_init", "sensor_adc_read",
            "gpio_bits_reset", "gpio_bits_set", "dwt_delay_us",
        ],
        "forbidden": [
            "light_init", "light_get_data", "gas_init", "gas_get_data",
            "bme280_init", "bme280_read", "i2c_config", "i2c_memory_read",
        ],
        "strings": [
            "course_pm25 boot",
            "sensor=pm25 adc=ADC2_CH6 PA6 led=PC8",
            "uart=USART1 PA9/PA10 115200 8N1",
            "pm25_value:%.2f",
        ],
    },
    "course_bme280": {
        "required": [
            "bme280_init", "bme280_read", "i2c_config", "i2c_lowlevel_init",
            "i2c_memory_read", "i2c_memory_write", "i2c_master_write_addr",
            "i2c_master_read_addr", "dwt_delay_ms",
        ],
        "disasm_extra": [
            "bme280_read_regs", "bme280_write_reg", "bme280_read_calibration",
            "i2c_memory_address_send",
        ],
        "forbidden": [
            "light_init", "light_get_data", "gas_init", "gas_get_data",
            "pm25_init", "pm25_get_data", "sensor_adc_init", "sensor_adc_read",
        ],
        "strings": [
            "course_bme280 boot",
            "sensor=bme280 i2c=I2C3 PA8/PC9 addr=0x76",
            "uart=USART1 PA9/PA10 115200 8N1",
            "bme280:pressure:%.2f hPa temperature:%.2f C",
        ],
    },
}


def run(args):
    return subprocess.run([str(a) for a in args], capture_output=True, text=True, errors="replace")


def sha256(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def parse_nm(elf):
    cp = run([NM, "-n", elf])
    if cp.returncode != 0:
        raise RuntimeError(f"nm failed: {cp.stderr}")
    symbols = {}
    for line in cp.stdout.splitlines():
        m = re.match(r"^([0-9a-fA-F]+)\s+([A-Za-z?])\s+(.+)$", line)
        if not m:
            continue
        addr = int(m.group(1), 16)
        typ = m.group(2)
        name = m.group(3).strip()
        symbols.setdefault(name, (addr, typ))
    return symbols


def disasm(elf, symbol):
    cp = run([OBJDUMP, "-d", f"--disassemble={symbol}", elf])
    if cp.returncode == 0 and symbol in cp.stdout:
        return cp.stdout
    cp = run([OBJDUMP, "-d", elf])
    text = cp.stdout
    pattern = re.compile(r"^[0-9a-fA-F]+ <" + re.escape(symbol) + r">:\s*$", re.M)
    m = pattern.search(text)
    if not m:
        return ""
    start = m.start()
    nxt = re.search(r"^[0-9a-fA-F]+ <[^>]+>:\s*$", text[m.end():], re.M)
    end = m.end() + nxt.start() if nxt else len(text)
    return text[start:end]


def add_check(checks, name, ok, detail=""):
    checks.append({"name": name, "ok": bool(ok), "detail": str(detail)})
    return ok


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default=str(DEFAULT_ROOT))
    parser.add_argument("--delivery", default=str(DEFAULT_DELIVERY))
    args = parser.parse_args()

    root = Path(args.root)
    delivery = Path(args.delivery)
    logs = delivery / "logs"
    artifacts = delivery / "artifacts"
    logs.mkdir(parents=True, exist_ok=True)

    source_checks = []
    target = (root / "device/soc/artery/at32f4xx/liteos_m/include/target_config.h").read_text(
        encoding="utf-8"
    )
    board_h = (root / "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h").read_text(
        encoding="utf-8"
    )
    board_c = (root / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c").read_text(
        encoding="utf-8"
    )
    add_check(
        source_checks,
        "heap size derived from linker symbols",
        "((UINTPTR)(&__heap_end) - (UINTPTR)(&__heap_start))" in target,
        "target_config.h",
    )
    add_check(
        source_checks,
        "USART1 PA9/PA10 macros",
        "PRINT_UART USART1" in board_h
        and "PRINT_UART_TX_PIN GPIO_PINS_9" in board_h
        and "PRINT_UART_RX_PIN GPIO_PINS_10" in board_h,
        "board.h",
    )
    add_check(
        source_checks,
        "USART1 115200 macro",
        "PRINT_UART_BAUDRATE 115200" in board_h,
        "board.h",
    )
    add_check(
        source_checks,
        "RX configured as input and receiver disabled",
        "gpio_init_struct.gpio_mode = GPIO_MODE_INPUT" in board_c
        and "usart_receiver_enable(PRINT_UART, FALSE)" in board_c,
        "board.c",
    )
    add_check(
        source_checks,
        "polling USART1 retarget present",
        "void Usart1_send_byte(uint8_t data)" in board_c
        and "usart_data_transmit(PRINT_UART, data)" in board_c,
        "board.c",
    )
    add_check(
        source_checks,
        "no old USART2 log path in board.c",
        "USART2_IRQHandler" not in board_c and "Usart2_send_byte" not in board_c,
        "board.c",
    )
    add_check(
        source_checks,
        "DMA RX path removed from board.c",
        "dma_channel_enable(DMA_CH_RX" not in board_c
        and "Usart2_dma_channel_config" not in board_c,
        "board.c",
    )

    all_results = {}
    for product, spec in PRODUCTS.items():
        checks = []
        entry = {"product": product, "checks": checks, "passed": False}

        bin_path = artifacts / product / f"{product}.bin"
        elf_path = artifacts / product / f"{product}.elf"
        add_check(checks, "BIN exists", bin_path.is_file(), bin_path)
        add_check(checks, "ELF exists", elf_path.is_file(), elf_path)
        if not bin_path.is_file() or not elf_path.is_file():
            all_results[product] = entry
            continue

        data = bin_path.read_bytes()
        add_check(checks, "BIN non-empty", len(data) > 0, len(data))
        add_check(checks, "BIN <= 1000 KiB", len(data) <= 1000 * 1024, len(data))

        sp = int.from_bytes(data[0:4], "little")
        reset = int.from_bytes(data[4:8], "little")
        add_check(checks, "initial SP in 96 KiB RAM", 0x20000000 <= sp <= 0x20018000, hex(sp))
        add_check(checks, "initial SP is 8-byte aligned", sp % 8 == 0, hex(sp))
        add_check(checks, "reset vector is Thumb", bool(reset & 1), hex(reset))
        add_check(
            checks,
            "reset vector inside image",
            0x08000000 <= (reset & ~1) < 0x08000000 + len(data),
            hex(reset & ~1),
        )

        readelf = run([READELF, "-h", elf_path]).stdout
        add_check(checks, "ELF machine is ARM", "Machine:" in readelf and "ARM" in readelf, readelf.splitlines()[8:12])
        abi = run([READELF, "-A", elf_path]).stdout
        add_check(checks, "hard-float ABI (VFP args)", "Tag_ABI_VFP_args: VFP registers" in abi, "")

        symbols = parse_nm(elf_path)
        required = COMMON_REQUIRED + spec["required"]
        missing = [name for name in required if name not in symbols]
        add_check(checks, "required symbols present", not missing, missing)

        fmissing = [name for name in spec["forbidden"] if name in symbols]
        add_check(checks, "other sensor code not linked", not fmissing, fmissing)

        if "USART2_IRQHandler" in symbols:
            usart2_type = symbols["USART2_IRQHandler"][1]
            add_check(
                checks,
                "USART2 IRQ handler only weak default",
                usart2_type.lower() == "w",
                usart2_type,
            )
        add_check(checks, "Usart2_send_byte absent", "Usart2_send_byte" not in symbols, "")

        start = symbols.get("__heap_start")
        end = symbols.get("__heap_end")
        lenth = symbols.get("__heap_lenth")
        if start and end:
            heap_start = start[0]
            heap_end = end[0]
            heap_size = heap_end - heap_start
            add_check(checks, "heap start in RAM", 0x20000000 <= heap_start < 0x20018000, hex(heap_start))
            add_check(checks, "heap end in RAM", 0x20000000 < heap_end <= 0x20018000, hex(heap_end))
            add_check(checks, "heap size positive", 0 < heap_size <= 96 * 1024, hex(heap_size))
            if lenth:
                add_check(
                    checks,
                    "__heap_lenth equals linker delta",
                    lenth[0] == heap_size,
                    f"{hex(lenth[0])} vs {hex(heap_size)}",
                )
            heap_dis = disasm(elf_path, "OsMemSystemInit")
            add_check(
                checks,
                "OsMemSystemInit reads both heap boundaries",
                f"{heap_start:08x}" in heap_dis.lower() and f"{heap_end:08x}" in heap_dis.lower(),
                "",
            )
            add_check(
                checks,
                "OsMemSystemInit has no fixed 200 KiB constant",
                "0x32000" not in heap_dis.lower() and "204800" not in heap_dis.lower(),
                "",
            )
            add_check(checks, "OsMemSystemInit calls LOS_MemInit", "<LOS_MemInit>" in heap_dis, "")
        else:
            add_check(checks, "heap boundary symbols present", False, "")

        uart_dis = disasm(elf_path, "uart_print_init")
        add_check(checks, "uart_print_init uses USART1", "40013800" in uart_dis.lower(), "")
        add_check(checks, "uart_print_init uses GPIOA", "40010800" in uart_dis.lower(), "")
        add_check(checks, "uart_print_init does not use USART2", "40004400" not in uart_dis.lower(), "")
        add_check(
            checks,
            "uart_print_init configures receiver and transmitter",
            "<usart_receiver_enable>" in uart_dis and "<usart_transmitter_enable>" in uart_dis,
            "",
        )
        fputc_dis = disasm(elf_path, "fputc")
        add_check(checks, "fputc calls Usart1_send_byte", "<Usart1_send_byte>" in fputc_dis, "")

        blobs = data
        for text in spec["strings"]:
            add_check(
                checks,
                f"log string present: {text}",
                text.encode("utf-8") in blobs,
                "",
            )
        add_check(checks, "LED demo strings absent", b"led on" not in blobs and b"led off" not in blobs, "")

        if product == "course_light":
            d = disasm(elf_path, "light_get_data")
            add_check(checks, "light reads ADC channel 5", "movs\tr0, #5" in d, "")
            add_check(checks, "light calls sensor_adc_read", "<sensor_adc_read>" in d, "")
        elif product == "course_gas":
            d = disasm(elf_path, "gas_get_data")
            add_check(checks, "gas reads ADC channel 4", "movs\tr0, #4" in d, "")
            add_check(checks, "gas calls sensor_adc_read", "<sensor_adc_read>" in d, "")
        elif product == "course_pm25":
            d = disasm(elf_path, "pm25_get_data")
            add_check(checks, "pm25 reads ADC channel 6", "movs\tr0, #6" in d, "")
            add_check(checks, "pm25 calls sensor_adc_read", "<sensor_adc_read>" in d, "")
            add_check(checks, "pm25 toggles PC8 LED", "<gpio_bits_reset>" in d and "<gpio_bits_set>" in d, "")
            add_check(checks, "pm25 uses 280/23/9680 us delays", "#280" in d and "#23" in d and "#9680" in d.replace("#0x25d0", "#9680"), "")
        elif product == "course_bme280":
            dinit = disasm(elf_path, "bme280_init")
            dread = disasm(elf_path, "bme280_read")
            dregs = disasm(elf_path, "bme280_read_regs")
            dwrite = disasm(elf_path, "bme280_write_reg")
            dcfg = disasm(elf_path, "i2c_config")
            add_check(checks, "bme280_init calls i2c_config", "<i2c_config>" in dinit, "")
            add_check(
                checks,
                "bme280_init uses calibrated DWT delays",
                dinit.count("<dwt_delay_ms>") >= 2 and "<osDelay>" not in dinit,
                "",
            )
            add_check(checks, "bme280_init uses BME280 reset/id values", "#182" in dinit and "#96" in dinit, "")
            add_check(checks, "bme280_read calls bme280_read_regs", "<bme280_read_regs>" in dread, "")
            add_check(checks, "bme280_read_regs calls i2c_memory_read", "<i2c_memory_read>" in dregs, "")
            add_check(checks, "i2c_config calls i2c_lowlevel_init", "<i2c_lowlevel_init>" in dcfg, "")
            add_check(
                checks,
                "BME280 read uses 8-bit address 0xEC",
                "movs\tr2, #236" in dregs and "movs\tr2, #118" not in dregs,
                "",
            )
            add_check(
                checks,
                "BME280 write uses 8-bit address 0xEC",
                "movs\tr2, #236" in dwrite and "movs\tr2, #118" not in dwrite,
                "",
            )

        dis_parts = ["# product: " + product, "# BIN: " + str(bin_path), ""]
        for sym in ["OsMemSystemInit", "uart_print_init", "Usart1_send_byte", "fputc"] + spec["required"] + spec.get("disasm_extra", []):
            chunk = disasm(elf_path, sym)
            if chunk:
                dis_parts.append(chunk)
        dis_path = logs / f"{product}.disassembly.txt"
        dis_path.write_text("\n".join(dis_parts), encoding="utf-8")

        entry["bin"] = {
            "path": str(bin_path),
            "size": len(data),
            "sha256": sha256(bin_path),
            "initial_sp": hex(sp),
            "reset_vector": hex(reset),
        }
        entry["elf"] = {"path": str(elf_path), "size": elf_path.stat().st_size, "sha256": sha256(elf_path)}
        entry["passed"] = all(c["ok"] for c in checks)
        all_results[product] = entry

        with (logs / f"{product}.verify.json").open("w", encoding="utf-8") as f:
            json.dump(entry, f, indent=2, ensure_ascii=False)
            f.write("\n")

        failed = [c for c in checks if not c["ok"]]
        print(f"{product}: {'PASS' if entry['passed'] else 'FAIL'} ({len(checks)-len(failed)}/{len(checks)})")
        for c in failed:
            print(f"  FAIL: {c['name']} {c['detail']}")

    source_entry = {
        "checks": source_checks,
        "passed": all(c["ok"] for c in source_checks),
    }
    with (logs / "source_checks.json").open("w", encoding="utf-8") as f:
        json.dump(source_entry, f, indent=2, ensure_ascii=False)
        f.write("\n")
    print(f"source checks: {'PASS' if source_entry['passed'] else 'FAIL'} ({sum(c['ok'] for c in source_checks)}/{len(source_checks)})")
    for c in source_checks:
        if not c["ok"]:
            print(f"  FAIL: {c['name']}")

    summary = {
        "products": all_results,
        "source_checks": source_entry,
        "all_passed": source_entry["passed"] and all(r.get("passed") for r in all_results.values()),
    }
    with (logs / "verify_all.json").open("w", encoding="utf-8") as f:
        json.dump(summary, f, indent=2, ensure_ascii=False)
        f.write("\n")
    print(f"ALL_PASSED={summary['all_passed']}")
    return 0 if summary["all_passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
