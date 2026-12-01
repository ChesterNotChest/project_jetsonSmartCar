import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys


EXAMPLES = {
    "boot": {"sources": ["boot.c"], "symbols": ["BootTask"]},
    "led": {"sources": ["led.c"], "symbols": ["LED_Task", "gpio_bits_set", "gpio_bits_reset"]},
    "motor": {"sources": ["motor.c", "motor_demo.c"],
              "symbols": ["MOTOR_Task", "motor_init", "Motor_Set_Pwm"]},
    "encoder": {"sources": ["motor.c", "encoder.c"],
                "symbols": ["EncoderTask", "motor_init", "ArchHwiCreate", "EncoderLine0", "EncoderLine2",
                            "EncoderLine9", "EncoderLine14"]},
}
SUPPORT_DIRECTORIES = (
    "vendor/arterytek", "device/board/arterytek", "device/soc/arterytek"
)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def support_hashes(root):
    return {
        str(path.relative_to(root)): digest(path)
        for directory in SUPPORT_DIRECTORIES
        for path in sorted((root / directory).rglob("*"))
        if path.is_file() and ".git" not in path.parts
    }


def write_json(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def prepare_product(root, example):
    name = "car_" + example
    destination = root / "vendor/course_car" / name
    ownership = destination / "course-generated.json"
    if destination.exists():
        if not ownership.is_file():
            raise RuntimeError("Refusing to replace an unowned product: " + str(destination))
        previous = json.loads(ownership.read_text(encoding="utf-8"))
        actual = {str(path.relative_to(destination)): digest(path)
                  for path in destination.rglob("*") if path.is_file() and path != ownership}
        if actual != previous["files"]:
            raise RuntimeError("Generated product has local edits; preserve them before retrying: " + str(destination))
    destination.mkdir(parents=True, exist_ok=True)
    original = root / "vendor/arterytek/at32f403a_demo"
    config = json.loads((original / "config.json").read_text(encoding="utf-8"))
    config["product_name"] = name
    write_json(destination / "config.json", config)
    (destination / "kernel_configs").mkdir(exist_ok=True)
    shutil.copy2(original / "kernel_configs/debug.config", destination / "kernel_configs/debug.config")
    write_json(destination / "ohos.build", {
        "parts": {"product_" + name: {"module_list": ["//vendor/course_car/" + name + ":" + name]}},
        "subsystem": "product_" + name,
    })
    (destination / "BUILD.gn").write_text(
        'import("//device/soc/arterytek/at32f403a_407/util/util.gni")\n'
        'at32_firmware("' + name + '") {\n'
        '  explicit_libs = [ "bootstrap", "broadcast", "course_app" ]\n'
        '  deps = [ "//build/lite:ohos", "app:course_app" ]\n'
        '  ldflags = [ "-Wl,--wrap=at32_board_init" ]\n'
        '}\n', encoding="utf-8")
    app = destination / "app"
    app.mkdir(exist_ok=True)
    sources = ["board_guard.c", *EXAMPLES[example]["sources"]]
    for filename in [*sources, "course_common.h", "motor.h"]:
        shutil.copy2(Path(__file__).resolve().parent / "apps" / filename, app / filename)
    source_list = ", ".join(json.dumps(filename) for filename in sources)
    (app / "BUILD.gn").write_text(
        'static_library("course_app") {\n'
        '  sources = [ ' + source_list + ' ]\n'
        '  include_dirs = [ ".", "//commonlibrary/utils_lite/include",\n'
        '    "//kernel/liteos_m/kal/cmsis", "//kernel/liteos_m/arch/include" ]\n'
        '  cflags = [ "-Wall", "-Wextra", "-Werror=implicit-function-declaration",\n'
        '    "-Werror=incompatible-pointer-types", "-Werror=return-type" ]\n'
        '}\n', encoding="utf-8")
    files = {str(path.relative_to(destination)): digest(path)
             for path in destination.rglob("*") if path.is_file() and path != ownership}
    write_json(ownership, {"example": example, "files": files})
    return name, destination


def capture(command, environment=None, cwd=None):
    return subprocess.check_output([str(part) for part in command], env=environment,
                                   cwd=cwd, text=True, stderr=subprocess.STDOUT)


def inspect_firmware(root, compiler, product, example, output):
    build = root / "out/at_start_f403a" / product
    binary = build / "bin" / (product + ".bin")
    elf = build / "unstripped/bin" / product
    data = binary.read_bytes()
    initial_stack, reset_vector = struct.unpack_from("<II", data)
    symbols_text = capture([compiler / "arm-none-eabi-nm", "-n", elf])
    symbols = {}
    for line in symbols_text.splitlines():
        fields = line.split()
        if len(fields) == 3:
            symbols[fields[2]] = {"address": int(fields[0], 16), "type": fields[1]}
    required = ["LOS_KernelInit", "LOS_Start", "OHOS_SystemInit", "__wrap_at32_board_init",
                *EXAMPLES[example]["symbols"]]
    forbidden = ["at32_board_init", "at32_led_init", "at32_led_toggle", "at32_button_init"]
    checks = {
        "initial_stack_in_configured_96k_ram": 0x20000000 < initial_stack <= 0x20018000 and initial_stack % 8 == 0,
        "reset_vector_thumb_in_image": reset_vector & 1 == 1 and 0x08000000 <= (reset_vector & ~1) < 0x08000000 + len(data),
        "kernel_and_app_symbols_linked": all(symbol in symbols for symbol in required),
        "official_led_button_code_removed": all(symbol not in symbols for symbol in forbidden),
    }
    if example in ("boot", "led"):
        checks["motor_driver_not_linked"] = all(
            symbol not in symbols for symbol in ("motor_init", "Motor_Set_Pwm", "tmr_channel_value_set"))
    disassembly = capture([compiler / "arm-none-eabi-objdump", "-d", "--disassemble=main", elf])
    checks["main_calls_guard_not_official_board_init"] = "<__wrap_at32_board_init>" in disassembly
    checks["elf_is_arm"] = "Machine:                           ARM" in capture(
        [compiler / "arm-none-eabi-readelf", "-h", elf])
    output.mkdir(parents=True, exist_ok=True)
    (output / "main.disassembly.txt").write_text(disassembly, encoding="utf-8")
    (output / "symbols.txt").write_text(symbols_text, encoding="utf-8")
    (output / "size.txt").write_text(capture([compiler / "arm-none-eabi-size", elf]), encoding="utf-8")
    files = [(binary, product + ".bin"), (build / "bin" / (product + ".hex"), product + ".hex"),
             (elf, product + ".elf"), (build / "bin/at32f403a_demo.map", product + ".map")]
    outputs = {}
    for source, filename in files:
        shutil.copy2(source, output / filename)
        outputs[filename] = {"bytes": source.stat().st_size, "sha256": digest(source)}
    report = {
        "product": product, "example": example, "checks": checks,
        "initial_stack": hex(initial_stack), "reset_vector": hex(reset_vector),
        "linked_symbols": {symbol: symbols.get(symbol) for symbol in required},
        "outputs": outputs, "hardware_tested": False, "flash_approved": False,
        "hardware_blockers": ["confirm full MCU part and flash capacity", "verified original firmware backup",
                              "confirm UART and clock on actual car"] + (
            ["resolve course motor channel/complementary-output contradictions", "calibrate encoder edge multiplier"]
            if example in ("motor", "encoder") else []),
    }
    write_json(output / "firmware-check.json", report)
    if not all(checks.values()):
        raise RuntimeError("Firmware static checks failed: " + json.dumps(checks))
    return report


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--ohos", type=Path, default=Path.home() / "ohos")
    parser.add_argument("--compiler", type=Path,
                        default=Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin")
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parent / "artifacts")
    parser.add_argument("--examples", nargs="+", choices=EXAMPLES, default=list(EXAMPLES))
    parser.add_argument("--prepare-only", action="store_true")
    arguments = parser.parse_args()
    if sys.platform != "linux":
        parser.error("Run this script with the WSL jetson Conda Python")
    root = arguments.ohos.resolve()
    compiler = arguments.compiler.resolve()
    output = arguments.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    environment = os.environ.copy()
    environment["PATH"] = os.pathsep.join([str(compiler), str(Path(sys.executable).parent),
                                          str(Path.home() / "ohos-tools/hc-gen"), environment["PATH"]])
    environment["PYTHONPATH"] = os.pathsep.join([str(root / "build"), str(root / "build/hb")])
    environment["CCACHE_DISABLE"] = "1"
    before = support_hashes(root)
    if not before:
        raise RuntimeError("Upstream support has not been installed")
    record = {"examples": {}, "support_files": len(before), "hardware_operations": "none",
              "builder_sha256": digest(Path(__file__).resolve())}
    status = 0
    try:
        record["compiler"] = capture([compiler / "arm-none-eabi-gcc", "--version"]).splitlines()[0]
        record["python"] = sys.version
        record["python_executable"] = sys.executable
        record["source_hb"] = capture([sys.executable, "-c",
            "import hb.resources.config; print(hb.resources.config.__file__)"], environment, root).strip()
        write_json(output / "python-packages.json", json.loads(capture(
            [sys.executable, "-m", "pip", "list", "--format=json"])))
        for example in arguments.examples:
            name, destination = prepare_product(root, example)
            current = {"product": name, "prepared": True,
                       "sources": json.loads((destination / "course-generated.json").read_text())}
            record["examples"][example] = current
            if arguments.prepare_only:
                continue
            log_path = output / (name + ".build.log")
            command = [sys.executable, str(root / "build.py"), "--python-dir", str(Path(sys.executable).parent),
                       "--product-name", name, "--ccache", "--no-prebuilt-sdk"]
            current["command"] = command
            print("Building " + name + " (ccache disabled)", flush=True)
            with log_path.open("w", encoding="utf-8") as log:
                process = subprocess.run(command, cwd=root, env=environment, stdout=log, stderr=subprocess.STDOUT)
            current["build_exit_code"] = process.returncode
            if process.returncode:
                print("\n".join(log_path.read_text(errors="replace").splitlines()[-30:]), flush=True)
                status = 1
                continue
            try:
                current["firmware"] = inspect_firmware(root, compiler, name, example, output / name)
                print(name + ": build and static checks passed", flush=True)
            except Exception as error:
                current["inspection_error"] = str(error)
                print(name + ": " + str(error), flush=True)
                status = 1
    finally:
        record["upstream_support_unchanged"] = before == support_hashes(root)
        write_json(output / "build-summary.json", record)
    return status if record["upstream_support_unchanged"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
