#!/usr/bin/env bash
# build_route_car.sh - route_car 交叉编译与产物收集（change 01，design 决策 6）
#
#   1. 在隔离树 ROOT 内调用 build.py --product-name route_car（禁用 ccache），
#      退出码写入日志。
#   2. 收集 out/slhsp104/route_car/ 下产物到 dist/firmware/：
#       route_car.bin / .elf / .hex / .map
#       （课程 soc 配置把 -Map 文件名硬编码为 HIHOPE-HH-SLHSP104.map，
#        收集时重命名为 route_car.map 并记录来源。）
#   3. 生成 evidence/build/resource_table.json（解析资源表头文件）。
#   4. 运行 verify_foundation.py 生成 evidence/build/foundation_check.json。
#   5. 生成 dist/firmware/manifest.json 与 dist/firmware/SHA256SUMS
#       （字段与 07 综合交付契约一致：输入树 hash、补丁顺序、工具版本、
#        退出码、产物 SHA-256、RAM/Flash、堆范围、资源表索引）。
#
# 用法：
#   bash build_route_car.sh
#   ROOT=$HOME/ohos-route-car bash build_route_car.sh
set -uo pipefail   # 不用 -e：构建失败也要收集证据与退出码

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$SCRIPT_DIR/../../.." && pwd)"
DIST="$REPO/project/dist/firmware"
EVID="$REPO/project/evidence/build"
ROOT="${ROOT:-$HOME/ohos-route-car}"
LOG="$EVID/build_route_car.log"

mkdir -p "$DIST" "$EVID"
: > "$LOG"
log() { echo "$@" | tee -a "$LOG"; }

log "=== route_car build ==="
log "$(date --iso-8601=seconds)"
log "root=$ROOT"

if [ ! -d "$ROOT/build" ] || [ ! -d "$ROOT/vendor/hihope/route_car" ]; then
  log "ERROR: workspace not prepared; run prepare_workspace.sh first"
  exit 2
fi

# 同步仓库最新产品目录与源码叠加层（课程包/补丁保持不变，由 prepare 负责），
# 保证每次构建都使用 firmware/ 当前内容，避免陈旧叠加层造成误判。
PRODUCT_SRC="$REPO/project/firmware/product/route_car"
SRC_OVERLAY="$REPO/project/firmware/src"
log "refreshing product + src overlay from repo"
rm -rf "$ROOT/vendor/hihope/route_car"
mkdir -p "$ROOT/vendor/hihope/route_car"
if command -v rsync >/dev/null 2>&1; then
  rsync -a "$PRODUCT_SRC/" "$ROOT/vendor/hihope/route_car/"
else
  cp -a "$PRODUCT_SRC/." "$ROOT/vendor/hihope/route_car/"
fi
rm -rf "$ROOT/vendor/hihope/route_car/demo/route_car"
mkdir -p "$ROOT/vendor/hihope/route_car/demo/route_car"
if command -v rsync >/dev/null 2>&1; then
  rsync -a "$SRC_OVERLAY/" "$ROOT/vendor/hihope/route_car/demo/route_car/"
else
  cp -a "$SRC_OVERLAY/." "$ROOT/vendor/hihope/route_car/demo/route_car/"
fi

cd "$ROOT"
# 注：design 原文含 --no-prebuilt-sdk，本树 hb（OHOS 4.1）不支持该参数，
# 已省略；--ccache 与 CCACHE_DISABLE=1 同时生效（后者优先，禁用 ccache）。
log "running: python3 build.py --product-name route_car --ccache (CCACHE_DISABLE=1)"
export CCACHE_DISABLE=1
python3 build.py --product-name route_car --ccache 2>&1 | tee -a "$LOG"
RC=${PIPESTATUS[0]}
log "build exit code: $RC"

if [ "$RC" -ne 0 ]; then
  log "BUILD FAILED; collecting partial evidence only"
  exit "$RC"
fi

OUT="$ROOT/out/slhsp104/route_car"
[ -d "$OUT" ] || { log "ERROR: build output missing: $OUT"; exit 3; }

# ---- 产物收集 ----
collect() { # src dst
  if [ -f "$1" ]; then
    cp -f "$1" "$2"
    log "collected $(basename "$2") from $1"
  else
    log "WARN: missing $1"
    return 1
  fi
}

collect "$OUT/bin/route_car.bin"   "$DIST/route_car.bin"  || \
  collect "$OUT/OHOS_Image.bin"    "$DIST/route_car.bin"
# 固件 ELF = at32f4xxx_firmware 的未剥离 executable
# （bin/route_car 已被 strip；OHOS_Image 是 build/lite 内核镜像，不含 route_car_app）
if collect "$OUT/unstripped/bin/route_car" "$DIST/route_car.elf"; then
  log "NOTE: elf collected from unstripped/bin/route_car"
elif collect "$OUT/bin/route_car" "$DIST/route_car.elf"; then
  log "WARN: unstripped elf missing; collected stripped bin/route_car"
else
  collect "$OUT/OHOS_Image" "$DIST/route_car.elf"
fi
collect "$OUT/bin/route_car.hex"   "$DIST/route_car.hex"
# 课程 soc BUILD.gn 硬编码 -Map=.../bin/HIHOPE-HH-SLHSP104.map
if collect "$OUT/bin/HIHOPE-HH-SLHSP104.map" "$DIST/route_car.map"; then
  log "NOTE: map collected from course-hardcoded name HIHOPE-HH-SLHSP104.map"
else
  collect "$OUT/bin/route_car.map" "$DIST/route_car.map"
fi

# ---- 资源表 + 静态核验 + manifest ----
log "generating resource_table.json"
python3 "$SCRIPT_DIR/make_manifest.py" --resource-table \
  --header "$REPO/project/firmware/src/platform/route_car_resources.h" \
  --out "$EVID/resource_table.json" 2>&1 | tee -a "$LOG"

log "running verify_foundation.py"
python3 "$SCRIPT_DIR/verify_foundation.py" \
  --repo "$REPO" --dist "$DIST" --evid "$EVID" --root "$ROOT" \
  2>&1 | tee -a "$LOG"
VR=${PIPESTATUS[0]}
log "verify_foundation exit code: $VR"

log "generating manifest.json + SHA256SUMS"
python3 "$SCRIPT_DIR/make_manifest.py" --manifest \
  --repo "$REPO" --dist "$DIST" --evid "$EVID" \
  --build-log "$LOG" --exit-code "$RC" \
  2>&1 | tee -a "$LOG"

# ---- 构建前后 exp_2/exp_3 不变性 ----
log "checking exp_2/exp_3 unchanged"
python3 "$SCRIPT_DIR/verify_foundation.py" --check-exp \
  --repo "$REPO" --evid "$EVID" 2>&1 | tee -a "$LOG"
EXPRC=$?

log "BUILD_DONE exit=$RC verify=$VR exp_check=$EXPRC"
if [ "$RC" -eq 0 ] && [ "$VR" -eq 0 ] && [ "$EXPRC" -eq 0 ]; then
  log "ALL_OK"
else
  log "PARTIAL_FAILURE (see codes above)"
  exit 1
fi
