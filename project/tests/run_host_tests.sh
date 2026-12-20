#!/usr/bin/env bash
# run_host_tests.sh - route_car 主机测试统一入口（tasks.md 4.1）
#
# 依次运行：
#   1. tests/build/test_product_sources.py   （仓库侧布局/入口，无需构建）
#   2. tests/foundation 三个 C 主机桩测试    （WSL gcc）
#   3. tests/build/test_ram_overflow.sh     （真实链接脚本的堆/RAM 超限阻断）
#   4. tests/build/test_manifest.py         （构建产物一致性，构建后有效）
# 命令、退出码与日志保存到 evidence/build/host_tests.log。
set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$SCRIPT_DIR/../.." && pwd)"
EVID="$REPO/project/evidence/build"
LOG="$EVID/host_tests.log"
mkdir -p "$EVID"
: > "$LOG"

log() { echo "$@" | tee -a "$LOG"; }

run_step() { # name cmd...
  local name="$1"; shift
  log "===== $name ====="
  log "\$ $*"
  "$@" >> "$LOG" 2>&1
  local rc=$?
  log "----- exit code: $rc -----"
  echo "$name: exit=$rc"
  return $rc
}

log "=== route_car host tests $(date --iso-8601=seconds) ==="
FAIL=0

run_step "test_product_sources" python3 "$SCRIPT_DIR/build/test_product_sources.py" || FAIL=$((FAIL + 1))
run_step "foundation_make_test" make -C "$SCRIPT_DIR/foundation" test || FAIL=$((FAIL + 1))
run_step "test_ram_overflow" bash "$SCRIPT_DIR/build/test_ram_overflow.sh" || FAIL=$((FAIL + 1))
run_step "test_manifest" python3 "$SCRIPT_DIR/build/test_manifest.py" || FAIL=$((FAIL + 1))

log "=== host tests done: $FAIL failures ==="
if [ "$FAIL" -eq 0 ]; then
  log "HOST_TESTS_OK"
else
  log "HOST_TESTS_FAILED"
  exit 1
fi
