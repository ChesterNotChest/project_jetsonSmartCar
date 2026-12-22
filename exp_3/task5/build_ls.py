#!/usr/bin/env python3
"""Build the two ls course demos in the prepared task6 OpenHarmony tree."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import argparse

REPO = Path(__file__).resolve().parents[2]
ROOT = Path(os.environ.get("LS_BUILD_ROOT", str(Path.home() / "ohos-task6-course")))
DELIVERY = Path(__file__).resolve().parent
COMPILER = Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"
PYTHON_DIR = Path.home() / "miniconda3/envs/jetson/bin"


def prepare_console(path):
    text = path.read_text()
    lock = "    intSave = LOS_IntLock();"
    restore = "    LOS_IntRestore(intSave);"
    if (lock in text) != (restore in text):
        raise ValueError("BSP printf interrupt-lock pair is incomplete")
    text = text.replace(lock, "").replace(restore, "")
    text = text.replace("unsigned int intSave = 0;", "")
    text = text.replace("if(len > 0)", "if(len >= 0)")
    if "LOS_IntLock(" in text or "LOS_IntRestore(" in text or "if(len >= 0)" not in text:
        raise ValueError("unexpected BSP printf layout")
    path.write_text(text)
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("products", nargs="*", metavar="PRODUCT")
    args = parser.parse_args()
    if set(args.products) - {"course_tem_hum", "course_gps"}:
        parser.error("products: course_tem_hum, course_gps")
    if not (ROOT / "build.py").is_file():
        raise SystemExit("Prepare the task6 course workspace first: " + str(ROOT))
    console_path = ROOT / "device/soc/artery/at32f4xx/liteos_m/system/dprintf.c"
    console_sha = prepare_console(console_path)
    env = dict(os.environ, PATH=f"{PYTHON_DIR}:{Path.home()}/ohos-tools/hc-gen:{COMPILER}:" + os.environ["PATH"],
               PYTHONPATH=f"{ROOT}/build:{ROOT}/build/hb", CCACHE_DISABLE="1")
    template = REPO / "exp_3/task6/src-course/vendor/task6/course_bme280"
    include_dirs = [".", "//commonlibrary/utils_lite/include", "//kernel/liteos_m/kal/cmsis",
                    "//device/soc/artery/at32f4xx/liteos_m/include", "//device/soc/artery/at32f4xx/libraries/drivers/inc"]
    for product, source, files, entry in [
        ("course_tem_hum", DELIVERY / "tem_hum", ["main.c", "tem_hum.c", "tem_hum.h"], "MAIN_Entry"),
        ("course_gps", DELIVERY / "tem_hum/task7/uart7_gps", ["main.c", "uart7_gps.c", "uart7_gps.h"], "GpsExampleEntry"),
    ]:
        if args.products and product not in args.products:
            continue
        target = ROOT / "vendor/taskls" / product
        target.mkdir(parents=True, exist_ok=True)
        for name in ["config.json", "ohos.build"]:
            text = (template / name).read_text().replace("course_bme280", product).replace("vendor/task6/", "vendor/taskls/")
            (target / name).write_text(text)
        shutil.copytree(template / "kernel_configs", target / "kernel_configs", dirs_exist_ok=True)
        demo = target / "demo"
        demo.mkdir(exist_ok=True)
        for name in files:
            shutil.copy2(source / name, demo / name)
        if product == "course_tem_hum":
            shutil.copy2(DELIVERY / "support/i2c_application.c", demo / "i2c_application.c")
            shutil.copy2(DELIVERY / "support/i2c_application.h", demo / "i2c_application.h")
        sources = [p.name for p in demo.glob("*.c")]
        (demo / "BUILD.gn").write_text('static_library("ls_demo") {\n sources = ' + json.dumps(sources) + '\n include_dirs = ' + json.dumps(include_dirs) + '\n cflags = ["-Wall", "-Wextra", "-Werror=implicit-function-declaration", "-Werror=incompatible-pointer-types", "-Werror=return-type"]\n}\n')
        (target / "BUILD.gn").write_text('import("//device/soc/artery/at32f4xx/util/util.gni")\nat32f4xxx_firmware("' + product + '") {\n explicit_libs = ["bootstrap", "broadcast", "ls_demo"]\n deps = ["//build/lite:ohos", "//vendor/taskls/' + product + '/demo:ls_demo"]\n}\n')
        command = [str(PYTHON_DIR / "python"), "build.py", "--python-dir", str(PYTHON_DIR), "--product-name", product, "--ccache", "--no-prebuilt-sdk"]
        log_dir = DELIVERY / "logs"
        log_dir.mkdir(exist_ok=True)
        with (log_dir / (product + ".log")).open("w") as log:
            result = subprocess.run(command, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT)
        if result.returncode:
            raise SystemExit(f"{product}: build failed ({result.returncode}); see {log_dir}")
        output = ROOT / "out/slhsp104" / product
        dest = DELIVERY / "firmware"
        dest.mkdir(exist_ok=True)
        artifacts = {}
        for ext, src in [("bin", output / "bin" / (product + ".bin")), ("hex", output / "bin" / (product + ".hex")), ("elf", output / "unstripped/bin" / product)]:
            name = product + "." + ext
            shutil.copy2(src, dest / name)
            artifacts[name] = {"size": src.stat().st_size, "sha256": hashlib.sha256(src.read_bytes()).hexdigest()}
        symbols = subprocess.check_output([str(COMPILER / "arm-none-eabi-nm"), str(dest / (product + ".elf"))], text=True)
        assert entry in symbols, "application entry missing"
        inputs = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in demo.iterdir() if p.suffix in (".c", ".h", ".gn")}
        summary = {"product": product, "command": command, "exit_code": result.returncode, "entry": entry, "artifacts": artifacts, "source_sha256": inputs, "bsp_console_sha256": console_sha}
        (log_dir / (product + ".json")).write_text(json.dumps(summary, indent=2) + "\n")
        print(product + ": BUILD_OK", flush=True)


if __name__ == "__main__":
    main()
