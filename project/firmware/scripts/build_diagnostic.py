#!/usr/bin/env python3
"""Build the isolated ROUTE_CAR_TEST_HOOKS diagnostic route_car image.

Artifacts default to project/dist/diagnostic and build evidence to
project/evidence/build/diagnostic.  The release dist/firmware tree is never
touched.  The wrapper only forces --diagnostic and delegates to
route_car_build.py, which temporarily injects -DROUTE_CAR_TEST_HOOKS into the
installed isolated-tree GN target cflags and restores the exact original file
before verification and publishing.
"""
from __future__ import annotations

import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import route_car_build as build  # noqa: E402


def main(argv: list[str]) -> int:
    args = list(argv)
    if "--diagnostic" not in args:
        args.append("--diagnostic")
    return build.main(args)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
