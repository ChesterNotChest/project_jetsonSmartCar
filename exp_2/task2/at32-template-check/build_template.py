import argparse
import hashlib
import json
from pathlib import Path
import re
import shlex
import struct
import subprocess
import xml.etree.ElementTree as ElementTree


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--uart-smoke-test", action="store_true")
    arguments = parser.parse_args()
    sdk = arguments.sdk.resolve()
    output = arguments.output.resolve()
    project = sdk / "project/at_start_f403a/templates/at32_ide"
    template = project.parent
    linker = project / "ldscripts/AT32F403AxG_FLASH.ld"
    project_xml = ElementTree.parse(project / ".project")
    sources = []
    for resource in project_xml.findall("./linkedResources/link"):
        location = resource.findtext("locationURI")
        match = re.fullmatch(r"PARENT-(\d+)-PROJECT_LOC/(.+)", location)
        if match is None:
            raise ValueError("Unsupported official project resource: " + location)
        source = (project.parents[int(match[1]) - 1] / match[2]).resolve()
        if source.suffix.lower() in [".c", ".s"]:
            source.relative_to(sdk)
            sources.append(source)
    if not sources or any(not source.is_file() for source in sources):
        raise ValueError("The official template source set is incomplete")
    if arguments.uart_smoke_test:
        excluded = {"at32f403a_407_board.c", "at32f403a_407_clock.c", "main.c"}
        sources = [source for source in sources if source.name not in excluded]
        sources.append(Path(__file__).resolve().with_name("uart_smoke_test.c"))
    includes = [
        sdk / "libraries/drivers/inc",
        sdk / "libraries/cmsis/cm4/core_support",
        sdk / "libraries/cmsis/cm4/device_support",
        sdk / "libraries/cmsis/cm4/device_support/startup/gcc",
        sdk / "project/at32f403a_407_board",
        template / "inc",
    ]
    input_files = sources + [linker, project / ".project", project / ".cproject"]
    input_files += [path for directory in includes for path in directory.rglob("*.h")]
    input_files = sorted(set(input_files))

    def input_name(path):
        return str(path.relative_to(sdk)) if path.is_relative_to(sdk) else "verification/" + path.name

    def hashes():
        return {input_name(path): hashlib.sha256(path.read_bytes()).hexdigest() for path in input_files}

    before = hashes()
    output.mkdir(parents=True, exist_ok=True)
    report = {"sdk": str(sdk), "template": str(project.relative_to(sdk)), "status": "building", "commands": [],
              "variant": "uart_smoke_test" if arguments.uart_smoke_test else "official_template"}
    with (output / "build.log").open("w", encoding="utf-8") as log:
        def run(command):
            command = [str(value) for value in command]
            log.write("$ " + shlex.join(command) + "\n")
            log.flush()
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            log.write(result.stdout + "\n")
            log.flush()
            report["commands"].append({"argv": command, "exit_code": result.returncode})
            if result.returncode:
                raise RuntimeError(result.stdout or "Command failed: " + shlex.join(command))
            return result.stdout

        try:
            report["sdk_commit"] = run(["git", "-c", "safe.directory=" + str(sdk), "-C", sdk, "rev-parse", "HEAD"]).strip()
            report["compiler"] = run(["arm-none-eabi-gcc", "--version"]).splitlines()[0]
            flags = ["-mcpu=cortex-m4", "-mthumb", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard"]
            defines = ["AT_START_F403A_V1", "TRACE", "OS_USE_TRACE_SEMIHOSTING_DEBUG", "AT32F403AVGT7", "USE_STDPERIPH_DRIVER"]
            objects = []
            for source in sources:
                destination = output / "objects" / Path(input_name(source)).with_suffix(".o")
                destination.parent.mkdir(parents=True, exist_ok=True)
                options = ["-x", "assembler-with-cpp"] if source.suffix.lower() == ".s" else ["-std=gnu11"]
                run(["arm-none-eabi-gcc", *flags, "-O0", "-g3", "-ffunction-sections", "-Wall", *options,
                     *["-D" + value for value in defines], *["-I" + str(path) for path in includes],
                     "-c", source, "-o", destination])
                objects.append(destination)
                print("Compiled " + input_name(source), flush=True)
            image_name = "at32_uart_smoke_test" if arguments.uart_smoke_test else "at32_official_template"
            elf = output / (image_name + ".elf")
            binary = output / (image_name + ".bin")
            hexadecimal = output / (image_name + ".hex")
            run(["arm-none-eabi-gcc", *flags, "--specs=nano.specs", "--specs=nosys.specs",
                 "-T", linker, "-Wl,--gc-sections", "-Wl,-Map=" + str(output / (image_name + ".map")),
                 *objects, "-o", elf])
            run(["arm-none-eabi-objcopy", "-O", "binary", elf, binary])
            run(["arm-none-eabi-objcopy", "-O", "ihex", elf, hexadecimal])
            report["size"] = run(["arm-none-eabi-size", elf]).strip()
            report["elf_header"] = run(["arm-none-eabi-readelf", "-h", elf])
            report["elf_attributes"] = run(["arm-none-eabi-readelf", "-A", elf])
            report["sections"] = run(["arm-none-eabi-objdump", "-h", elf])
            contents = binary.read_bytes()
            initial_stack, reset_vector = struct.unpack_from("<II", contents)
            if not (0x20000000 < initial_stack <= 0x20018000 and initial_stack % 8 == 0):
                raise ValueError("Invalid initial stack for the official template RAM region")
            if not (reset_vector & 1 and 0x08000000 <= (reset_vector & ~1) < 0x08000000 + len(contents)):
                raise ValueError("Invalid Thumb reset vector for the official template Flash region")
            report["image"] = {"flash_base": "0x08000000", "initial_stack": hex(initial_stack),
                               "reset_vector": hex(reset_vector), "bytes": len(contents),
                               "sha256": hashlib.sha256(contents).hexdigest()}
            report["artifacts"] = [str(path) for path in [elf, binary, hexadecimal]]
            report["status"] = "build_and_static_image_checks_passed"
            print(report["size"], flush=True)
            print(json.dumps(report["image"], ensure_ascii=False), flush=True)
        except Exception as error:
            report["status"] = "failed"
            report["error"] = str(error)
            raise
        finally:
            report["input_sha256"] = before
            report["inputs_unchanged"] = before == hashes()
            (output / "build_result.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
