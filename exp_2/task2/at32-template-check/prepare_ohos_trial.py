import argparse
import json
from pathlib import Path
import shutil
import subprocess


def link_children(source, destination, excluded=()):
    destination.mkdir(parents=True, exist_ok=False)
    for entry in source.iterdir():
        if entry.name not in excluded:
            (destination / entry.name).symlink_to(entry, target_is_directory=entry.is_dir())


def main():
    parser = argparse.ArgumentParser(description="Create an additive AT32 OpenHarmony build sandbox")
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--device", type=Path, required=True)
    parser.add_argument("--vendor", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    arguments = parser.parse_args()
    source = arguments.source.resolve()
    output = arguments.output.absolute()
    if output.exists():
        raise FileExistsError("Refusing to reuse existing sandbox: " + str(output))
    if source in output.parents or output in source.parents:
        raise ValueError("Sandbox must be outside the original source tree")
    for package in (arguments.device, arguments.vendor):
        if not (package / "LICENSE").is_file():
            raise ValueError("Expected an upstream package with LICENSE: " + str(package))
    link_children(source, output, ("build", "device", "vendor", "out", "prebuilts", "ohos_config.json"))
    shutil.copytree(source / "build", output / "build", symlinks=True)
    link_children(source / "vendor", output / "vendor", ("arterytek",))
    link_children(source / "device", output / "device", ("board", "soc"))
    for category in ("board", "soc"):
        link_children(source / "device" / category, output / "device" / category, ("arterytek",))
        shutil.copytree(arguments.device / category / "arterytek", output / "device" / category / "arterytek")
    shutil.copytree(arguments.vendor / "arterytek", output / "vendor" / "arterytek")
    for name in ("device", "vendor"):
        package = getattr(arguments, name)
        shutil.copyfile(package / "LICENSE", output / ("UPSTREAM_" + name.upper() + "_LICENSE"))
    manifest = {"source": str(source), "sandbox": str(output), "packages": {}}
    for name in ("device", "vendor"):
        package = getattr(arguments, name)
        commit = subprocess.check_output(["git", "-C", str(package), "rev-parse", "HEAD"], text=True).strip()
        manifest["packages"][name] = {"source": str(package.resolve()), "commit": commit}
    (output / "at32_trial_manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
