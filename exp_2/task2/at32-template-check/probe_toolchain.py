import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description="Independent Cortex-M4 compiler and C library probes")
    parser.add_argument("--compiler-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    arguments = parser.parse_args()
    output = arguments.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    compiler = arguments.compiler_dir.resolve() / "arm-none-eabi-gcc"
    cxx = arguments.compiler_dir.resolve() / "arm-none-eabi-g++"
    probes = Path(__file__).resolve().parent / "probes"
    flags = ["-mcpu=cortex-m4", "-mthumb", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard"]
    report = {"compiler": str(compiler), "results": {}, "input_sha256": {}}

    def run(name, command):
        result = subprocess.run([str(argument) for argument in command],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=30)
        (output / (name + ".log")).write_text(result.stdout, encoding="utf-8")
        report["results"][name] = {"command": [str(argument) for argument in command],
                                   "exit_code": result.returncode, "output": result.stdout}

    run("compiler_version", [compiler, "--version"])
    run("compiler_target", [compiler, "-dumpmachine"])
    run("c_int64_format", [compiler, *flags, "-std=c11", "-Werror", "-c", probes / "prid64.c",
                           "-o", output / "prid64.o"])
    run("cxx_headers", [cxx, *flags, "-std=c++11", "-Werror", "-c", probes / "cpp_headers.cpp",
                        "-o", output / "cpp_headers.o"])
    run("c_headers_and_expansion", [compiler, *flags, "-E", "-H", probes / "prid64.c"])
    for source in probes.iterdir():
        if source.is_file():
            report["input_sha256"][source.name] = hashlib.sha256(source.read_bytes()).hexdigest()
    report["all_compile_probes_passed"] = all(
        report["results"][name]["exit_code"] == 0 for name in ("c_int64_format", "cxx_headers"))
    (output / "result.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"compiler": str(compiler), "all_compile_probes_passed": report["all_compile_probes_passed"],
                      "exit_codes": {name: value["exit_code"] for name, value in report["results"].items()}}, indent=2))
    raise SystemExit(0 if report["all_compile_probes_passed"] else 1)


if __name__ == "__main__":
    main()
