#!/usr/bin/env bash
# Run route_car build/script host tests in WSL.
# Usage: bash tests/build/run_tests.sh
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
PYTHON="${PYTHON:-python3}"
cd "$PROJECT_ROOT"
echo "=== route_car tests/build ==="
"$PYTHON" tests/build/test_product_sources.py -v
"$PYTHON" tests/build/test_verify_and_manifest.py -v
"$PYTHON" tests/build/test_diagnostic_build.py -v
if [ "$(uname -s)" = "Linux" ]; then
  "$PYTHON" tests/build/test_prepare_workspace.py -v
else
  echo "SKIP prepare integration tests: requires WSL/Linux bash/rsync/patch"
fi
