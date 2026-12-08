#!/usr/bin/env python3
"""Apply the minimal course heap-size fix to an isolated task4 workspace.

Only the workspace copy is modified.  The original course package under
exp_2/task2/附件 and the user's ~/ohos tree are refused.

The course file uses CRLF; the byte-level replacement preserves the existing
line ending so the resulting patch is a single changed line.
"""
import argparse
import shutil
from pathlib import Path

DEFAULT = Path("/home/chest/ohos-task4-course/device/soc/artery/"
               "at32f4xx/liteos_m/include/target_config.h")
OLD_PREFIX = b"#define LOSCFG_SYS_HEAP_SIZE"
OLD_VALUE = b"200*1024"
NEW = (b"#define LOSCFG_SYS_HEAP_SIZE                                "
       b"((uint32_t)((uintptr_t)&__heap_end - (uintptr_t)&__heap_start))")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--target", type=Path, default=DEFAULT)
    parser.add_argument("--backup", type=Path,
                        default=Path("/tmp/target_config.h.before_heapfix"))
    args = parser.parse_args()

    target = args.target.resolve()
    text = str(target)
    if "exp_2/task2/附件" in text:
        raise SystemExit("refusing to modify the original course package")
    if target == (Path.home() / "ohos").resolve() or \
            (Path.home() / "ohos").resolve() in target.parents:
        raise SystemExit("refusing to modify ~/ohos")
    if not target.is_file():
        raise SystemExit("target not found: " + str(target))

    source = target.read_bytes()
    if NEW in source:
        print("already fixed:", target)
        return 0

    lines = source.splitlines(keepends=True)
    hits = []
    for index, line in enumerate(lines):
        if line.lstrip().startswith(OLD_PREFIX) and OLD_VALUE in line:
            hits.append(index)
    if len(hits) != 1:
        raise SystemExit("unexpected heap line count: %d" % len(hits))

    line = lines[hits[0]]
    if line.endswith(b"\r\n"):
        ending = b"\r\n"
    elif line.endswith(b"\n"):
        ending = b"\n"
    else:
        ending = b""
    lines[hits[0]] = NEW + ending

    args.backup.write_bytes(source)
    target.write_bytes(b"".join(lines))
    print("fixed:", target)
    print("backup:", args.backup)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
