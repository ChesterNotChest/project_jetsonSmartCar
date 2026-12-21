#!/usr/bin/env bash
# Run the route_car stack-usage gate tests (unit + positive/negative real ARM tests).
set -euo pipefail
cd "$(dirname "$0")"
PYTHON="${PYTHON:-python3}"
"$PYTHON" -m unittest -v test_check_stack_usage
