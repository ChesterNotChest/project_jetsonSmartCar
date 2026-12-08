#!/usr/bin/env python3
"""Generate the CRLF-preserving unified diff for the USART1 log fix."""
import subprocess
from pathlib import Path

ROOT = Path("/home/chest/ohos-task4-serial")
EXP = Path("/mnt/e/project_jetsonSmartCar/exp_2/task4/serialfix")
ORIG = ROOT / "serialfix/orig"
HEADER = b"""\
# course task4 log-only fix: USART2 PD5/PD6 -> USART1 PA9/PA10
# Apply from the isolated OpenHarmony tree root:
#   patch -p1 < exp_2/task4/serialfix/usart1_log_path.patch
# This patch preserves the course BSP CRLF line endings.
#
"""

FILES = [
    ("device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h",
     "at32f403a_407_board.h"),
    ("device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c",
     "at32f403a_407_board.c"),
]


def main():
    chunks = [HEADER]
    for rel, name in FILES:
        old = ORIG / name
        new = ROOT / rel
        result = subprocess.run(
            ["diff", "-u", "--label", "a/" + rel, "--label", "b/" + rel,
             str(old), str(new)],
            capture_output=True, check=False)
        if result.returncode not in (0, 1):
            raise SystemExit(result.stderr.decode("utf-8", "replace"))
        chunks.append(result.stdout)
        chunks.append(b"\n")
    EXP.mkdir(parents=True, exist_ok=True)
    (EXP / "usart1_log_path.patch").write_bytes(b"".join(chunks))
    because = "patched" if any(
        (ORIG / name).read_bytes() != (ROOT / rel).read_bytes()
        for rel, name in FILES) else "unchanged"
    print("combined patch written; files are " + because)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
