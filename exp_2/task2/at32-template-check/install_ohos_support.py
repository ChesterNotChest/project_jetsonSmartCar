import argparse
import datetime
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tarfile


def fingerprints(root):
    return {
        str(path.relative_to(root)): ("symlink:" + str(path.readlink()) if path.is_symlink()
                                    else hashlib.sha256(path.read_bytes()).hexdigest())
        for directory in (root / "vendor", root / "device")
        for path in sorted(directory.rglob("*")) if path.is_symlink() or path.is_file()
    }


def main():
    parser = argparse.ArgumentParser(description="Back up original vendor/device, then add official AT32 support")
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--device", type=Path, required=True)
    parser.add_argument("--vendor", type=Path, required=True)
    parser.add_argument("--backup", type=Path, required=True)
    parser.add_argument("--verify-existing-backup", action="store_true")
    arguments = parser.parse_args()
    root = arguments.source.resolve()
    backup = arguments.backup.resolve()
    if backup.exists() and not arguments.verify_existing_backup:
        raise FileExistsError("Refusing to overwrite an existing backup: " + str(backup))
    if arguments.verify_existing_backup and (not backup.is_dir() or (backup / "manifest.json").exists()):
        raise ValueError("Only an uncompleted backup directory can be reverified")
    packages = {
        "vendor/arterytek": arguments.vendor / "arterytek",
        "device/board/arterytek": arguments.device / "board/arterytek",
        "device/soc/arterytek": arguments.device / "soc/arterytek",
    }
    for relative, source in packages.items():
        if not source.is_dir() or (root / relative).exists():
            raise ValueError("Missing source or destination already exists: " + relative)
    backup.mkdir(parents=True, exist_ok=arguments.verify_existing_backup)
    before = fingerprints(root)
    archive = backup / "openharmony-original-vendor-device.tar.gz"
    if not arguments.verify_existing_backup:
        subprocess.run(["tar", "-czf", str(archive), "-C", str(root), "vendor", "device"], check=True)
    verified = {}
    with tarfile.open(archive, "r:gz") as contents:
        for member in contents:
            if member.issym():
                verified[member.name] = "symlink:" + member.linkname
            elif member.isfile() or member.islnk():
                with contents.extractfile(member) as stream:
                    verified[member.name] = hashlib.sha256(stream.read()).hexdigest()
    if verified != before or fingerprints(root) != before:
        raise RuntimeError("Backup verification failed; no support packages installed")
    manifest = {
        "time_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "original_root": str(root), "backup_archive": str(archive),
        "archive_sha256": hashlib.sha256(archive.read_bytes()).hexdigest(),
        "original_file_count": len(before), "original_sha256": before,
        "archive_contents_verified": True, "upstreams": {}, "added_paths": list(packages),
    }
    for name in ("device", "vendor"):
        source = getattr(arguments, name)
        manifest["upstreams"][name] = {
            "commit": subprocess.check_output(["git", "-C", str(source), "rev-parse", "HEAD"], text=True).strip(),
            "origin": subprocess.check_output(["git", "-C", str(source), "remote", "get-url", "origin"], text=True).strip(),
        }
    manifest_path = backup / "manifest.json"
    manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    for relative, source in packages.items():
        shutil.copytree(source, root / relative)
    after = fingerprints(root)
    manifest["original_files_unchanged_after_install"] = all(after.get(name) == checksum for name, checksum in before.items())
    manifest["added_file_count"] = len(after.keys() - before.keys())
    manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    if not manifest["original_files_unchanged_after_install"]:
        raise RuntimeError("Original source fingerprint changed during installation")
    print(json.dumps({name: value for name, value in manifest.items() if name != "original_sha256"}, indent=2))


if __name__ == "__main__":
    main()
