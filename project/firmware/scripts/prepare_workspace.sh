#!/usr/bin/env bash
# prepare_workspace.sh - route_car 隔离树准备（change 01，design 决策 6）
#
# 步骤：
#   1. 从 SRC（OpenHarmony 4.1 源码树）复制隔离树，排除 out/.repo/.git/vendor/device；
#      已存在则复用并只刷新课程包/产品/源码/补丁。
#   2. 安装课程 vendor/device：优先仓库课程附件 PKG（exp_2/task2/附件），
#      本机没有附件时回退到 SRC 树内已安装的课程包（记录来源）。
#   3. 按课程真实产品布局把 firmware/product/route_car/ 安装为
#      vendor/hihope/route_car/（课程原产品目录保持原样），
#      并把 firmware/src/ 叠加为 vendor/hihope/route_car/demo/route_car/。
#   4. 按编号顺序应用 firmware/patches/*.patch：
#      课程文件为 CRLF 行尾，先就地转为 LF 再以 patch --binary 应用
#      （补丁在仓库内保持 LF），记录每个目标文件补丁前后 SHA-256。
#   5. 记录产品布局清单、输入树 hash、补丁顺序、工具版本到 evidence/build/。
#   6. 全程不写 SRC（~/ohos 或 ~/openharmony4.1）。
#
# 用法：
#   bash prepare_workspace.sh
#   ROOT=$HOME/ohos-route-car OHOS_SRC=$HOME/openharmony4.1 bash prepare_workspace.sh
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$SCRIPT_DIR/../../.." && pwd)"          # 仓库根
FIRMWARE_DIR="$REPO/project/firmware"
PRODUCT_SRC="$FIRMWARE_DIR/product/route_car"
SRC_OVERLAY="$FIRMWARE_DIR/src"
PATCH_DIR="$FIRMWARE_DIR/patches"
EVID_DIR="$REPO/project/evidence/build"

ROOT="${ROOT:-$HOME/ohos-route-car}"
if [ -n "${OHOS_SRC:-}" ]; then
  SRC="$OHOS_SRC"
elif [ -d "$HOME/ohos" ]; then
  SRC="$HOME/ohos"
else
  SRC="$HOME/openharmony4.1"
fi
PKG="${PKG:-$REPO/exp_2/task2/附件}"
LOG="$EVID_DIR/prepare_workspace.log"
LAYOUT_JSON="$EVID_DIR/product_layout.json"
INPUT_JSON="$EVID_DIR/input_tree.json"
EXP_BASELINE="$EVID_DIR/exp2_exp3_baseline.json"

mkdir -p "$EVID_DIR" "$ROOT"

: > "$LOG"
log() { echo "$@" | tee -a "$LOG"; }

log "=== route_car workspace preparation ==="
log "$(date --iso-8601=seconds)"
log "root=$ROOT"
log "src=$SRC"
log "pkg=$PKG (course package; falls back to SRC tree)"
log "product_src=$PRODUCT_SRC"
log "overlay=$SRC_OVERLAY"
log "patches=$PATCH_DIR"

# ---- 路径守卫：ROOT 不得等于或位于 SRC 内 ----
if [ ! -d "$SRC" ]; then
  log "ERROR: OpenHarmony source tree not found: $SRC"
  exit 2
fi
ROOT_REAL="$(realpath -m "$ROOT")"
SRC_REAL="$(realpath -m "$SRC")"
if [ "$ROOT_REAL" = "$SRC_REAL" ]; then
  log "ERROR: refusing to use the source tree itself as the workspace"
  exit 5
fi
case "$ROOT_REAL/" in
  "$SRC_REAL/"*)
    log "ERROR: workspace must not be inside the source tree: $ROOT"
    exit 6
    ;;
esac

# ---- 1. 隔离树复制 ----
if [ ! -d "$ROOT/build" ]; then
  log "creating isolated workspace (full copy, no out/.repo/.git/vendor/device)"
  mkdir -p "$ROOT"
  if command -v rsync >/dev/null 2>&1; then
    rsync -a --exclude=/out --exclude=/.repo --exclude=/.git \
      --exclude=/vendor --exclude=/device "$SRC/" "$ROOT/" 2>&1 | tee -a "$LOG"
  else
    log "rsync not found; using cp -a (slower)"
    (cd "$SRC" && tar cf - --exclude=./out --exclude=./.repo --exclude=./.git \
      --exclude=./vendor --exclude=./device .) | (cd "$ROOT" && tar xf -) 2>&1 | tee -a "$LOG"
  fi
else
  log "workspace already exists; refreshing course package, product and overlay only"
fi

# ---- 2. 课程 vendor/device ----
PKG_SOURCE="$PKG"
if [ ! -d "$PKG/vendor" ] || [ ! -d "$PKG/device" ]; then
  log "NOTE: course attachments not found at $PKG; installing course package from SRC tree"
  PKG_SOURCE="$SRC"
fi
if [ ! -d "$PKG_SOURCE/vendor" ] || [ ! -d "$PKG_SOURCE/device" ]; then
  log "ERROR: no course vendor/device in $PKG_SOURCE either"
  exit 3
fi
mkdir -p "$ROOT/vendor" "$ROOT/device"
if command -v rsync >/dev/null 2>&1; then
  rsync -a "$PKG_SOURCE/vendor/" "$ROOT/vendor/" 2>&1 | tee -a "$LOG"
  rsync -a "$PKG_SOURCE/device/" "$ROOT/device/" 2>&1 | tee -a "$LOG"
else
  cp -a "$PKG_SOURCE/vendor/." "$ROOT/vendor/"
  cp -a "$PKG_SOURCE/device/." "$ROOT/device/"
fi
log "course package installed from: $PKG_SOURCE"

# ---- 3. route_car 产品安装 + 源码叠加 ----
[ -d "$PRODUCT_SRC" ] || { log "ERROR: product dir missing: $PRODUCT_SRC"; exit 4; }
[ -d "$SRC_OVERLAY" ] || { log "ERROR: src overlay missing: $SRC_OVERLAY"; exit 4; }
if [ -d "$ROOT/vendor/hihope/route_car" ]; then
  rm -rf "$ROOT/vendor/hihope/route_car"
fi
mkdir -p "$ROOT/vendor/hihope/route_car"
if command -v rsync >/dev/null 2>&1; then
  rsync -a "$PRODUCT_SRC/" "$ROOT/vendor/hihope/route_car/"
else
  cp -a "$PRODUCT_SRC/." "$ROOT/vendor/hihope/route_car/"
fi
if [ -d "$ROOT/vendor/hihope/route_car/demo/route_car" ]; then
  rm -rf "$ROOT/vendor/hihope/route_car/demo/route_car"
fi
mkdir -p "$ROOT/vendor/hihope/route_car/demo/route_car"
if command -v rsync >/dev/null 2>&1; then
  rsync -a "$SRC_OVERLAY/" "$ROOT/vendor/hihope/route_car/demo/route_car/"
else
  cp -a "$SRC_OVERLAY/." "$ROOT/vendor/hihope/route_car/demo/route_car/"
fi
log "product installed: vendor/hihope/route_car (course HIHOPE-HH-SLHSP104 kept as-is)"

# ---- 4. 补丁按编号顺序应用（先 CRLF -> LF，再 patch --binary） ----
# 注意：一个补丁文件可含多个目标（如 0002 含 board.h + board.c），
# 整补丁只应用一次；目标列表仅用于 LF 转换与补丁前后哈希记录。
PATCH_INDEX=0
for pf in "$PATCH_DIR"/*.patch; do
  [ -e "$pf" ] || continue
  PATCH_INDEX=$((PATCH_INDEX + 1))
  pname="$(basename "$pf")"
  log "--- patch [$PATCH_INDEX] $pname ---"
  # 从补丁头提取目标文件（--- a/<path>）
  targets="$(grep -E '^--- a/' "$pf" | sed 's|^--- a/||')"
  [ -n "$targets" ] || { log "ERROR: no targets in $pname"; exit 7; }
  for t in $targets; do
    tf="$ROOT/$t"
    if [ ! -f "$tf" ]; then
      log "ERROR: patch target missing in workspace: $t"
      exit 7
    fi
    before="$(sha256sum "$tf" | cut -d' ' -f1)"
    sed -i 's/\r$//' "$tf"   # 课程文件 CRLF -> LF，补丁保持 LF
    mid="$(sha256sum "$tf" | cut -d' ' -f1)"
    log "  prepared $t pre=$before lf=$mid"
  done
  if patch -p1 --binary --no-backup-if-mismatch -d "$ROOT" -i "$pf" >>"$LOG" 2>&1; then
    for t in $targets; do
      after="$(sha256sum "$ROOT/$t" | cut -d' ' -f1)"
      log "  applied $t post=$after"
    done
  else
    log "ERROR: patch $pname failed (see log above)"
    exit 8
  fi
done
log "patches applied: $PATCH_INDEX"

# ---- 5. 记录：产品布局清单 / 输入树 hash / 工具版本 / exp 基线 ----
log "recording product layout manifest"
python3 - "$ROOT/vendor/hihope/route_car" "$LAYOUT_JSON" <<'PYEOF'
import hashlib, json, os, sys
root, out = sys.argv[1], sys.argv[2]
items = []
for dirpath, _dirs, files in os.walk(root):
    for fn in sorted(files):
        p = os.path.join(dirpath, fn)
        rel = os.path.relpath(p, root).replace("\\", "/")
        h = hashlib.sha256(open(p, "rb").read()).hexdigest()
        items.append({"path": "vendor/hihope/route_car/" + rel,
                      "size": os.path.getsize(p), "sha256": h})
json.dump({"schema": "product-layout-v1", "product": "route_car",
           "files": items, "count": len(items)},
          open(out, "w"), indent=2, sort_keys=True)
print(f"layout manifest: {len(items)} files")
PYEOF

log "recording input tree hash (this takes a while on first run)"
INPUT_HASH="$(cd "$SRC" && find . -type f \
  -not -path './out/*' -not -path './.repo/*' -not -path './.git/*' \
  -print0 | sort -z | xargs -0 sha256sum | sha256sum | cut -d' ' -f1)"
GCC_VER="$(arm-none-eabi-gcc --version 2>/dev/null | head -1 || echo 'arm-none-eabi-gcc: unknown')"
PY_VER="$(python3 --version 2>&1 || echo unknown)"
python3 - "$INPUT_JSON" "$INPUT_HASH" "$GCC_VER" "$PY_VER" "$SRC" "$PATCH_INDEX" <<'PYEOF'
import json, sys
out, tree_hash, gcc, py, src, npatches = sys.argv[1:7]
json.dump({"schema": "input-tree-v1", "src": src, "tree_sha256": tree_hash,
           "toolchain": gcc, "python": py, "patch_count": int(npatches),
           "patch_order": ["%04d" % i for i in range(1, int(npatches) + 1)]},
          open(out, "w"), indent=2, sort_keys=True)
PYEOF
log "input tree sha256=$INPUT_HASH"
log "toolchain: $GCC_VER"
log "python: $PY_VER"

log "recording exp_2/exp_3 baseline hash (must stay unchanged through build)"
python3 - "$REPO/exp_2" "$REPO/exp_3" "$EXP_BASELINE" <<'PYEOF'
import hashlib, json, os, sys
def tree_hash(root):
    h = hashlib.sha256()
    for dirpath, _dirs, files in os.walk(root):
        for fn in sorted(files):
            p = os.path.join(dirpath, fn)
            rel = os.path.relpath(p, root).replace("\\", "/")
            h.update(rel.encode()); h.update(b"\0")
            h.update(open(p, "rb").read())
    return h.hexdigest()
out = {"schema": "exp-baseline-v1",
       "exp_2_sha256": tree_hash(sys.argv[1]),
       "exp_3_sha256": tree_hash(sys.argv[2])}
json.dump(out, open(sys.argv[3], "w"), indent=2, sort_keys=True)
PYEOF

log "PREPARE_OK=$ROOT"
du -sh "$ROOT" | tee -a "$LOG"
