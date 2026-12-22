#!/usr/bin/env bash
# test_ram_overflow.sh - 堆/RAM 超限链接阻断测试（tasks.md 4.2 / spec
# "资源超限链接阻断" 场景）
# 原始实现：yggdts <yggdts2024@163.com>，origin/ls@960261d。
# 集成：chester；增加正常链接对照、固定工具链与证据输出。
#
# 用真实的 AT32F403AxC_FLASH.ld（96 KiB RAM）链接一个静态数组超过 RAM 上限的
# 目标文件，断言链接器以非零退出码失败并输出 region overflow 类信息——
# 即固定线程栈/队列/静态缓冲使 RAM 或堆边界超限时，构建不产出可烧录镜像。
#
# 用法：
#   bash test_ram_overflow.sh                     # 链接脚本取自 OHOS_SRC 或默认树
#   ROOT=$HOME/ohos-route-car bash test_ram_overflow.sh   # 取自隔离树
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
ROOT="${ROOT:-${OHOS_SRC:-$HOME/ohos-route-car}}"
COMPILER="${COMPILER:-$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin}"
PYTHON="${PYTHON:-python3}"
export PATH="$COMPILER:$PATH"
EVIDENCE_DIR="${EVIDENCE_DIR:-$PROJECT_ROOT/evidence/build/ram_overflow}"
mkdir -p "$EVIDENCE_DIR"
rm -f "$EVIDENCE_DIR/result.json"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

LD="$ROOT/device/soc/artery/at32f4xx/liteos_m/startup/AT32F403AxC_FLASH.ld"
if [ ! -f "$LD" ]; then
  echo "ERROR: AT32F403AxC_FLASH.ld not found (set ROOT or OHOS_SRC)"
  exit 2
fi
echo "linker script: $LD"
arm-none-eabi-gcc --version | head -1

# 超大静态数组（128 KiB）：越过 96 KiB RAM 区域上限，链接必然失败
cat > "$WORK/overflow.c" <<'EOF'
#include <stdint.h>
#ifndef BUFFER_SIZE
#define BUFFER_SIZE (128 * 1024)
#endif
static volatile uint8_t giant[BUFFER_SIZE];
int main(void)
{
    (void)giant[0];
    return 0;
}
EOF

FLAGS=(-mcpu=cortex-m4 -mthumb -nostdlib -Wl,--entry=main -T "$LD")
# 正常对照排除工具链或链接脚本缺失引起的失败。
if ! arm-none-eabi-gcc "${FLAGS[@]}" -DBUFFER_SIZE=32 "$WORK/overflow.c" \
  -o "$WORK/control.elf" > "$EVIDENCE_DIR/control.log" 2>&1; then
  cat "$EVIDENCE_DIR/control.log"
  echo "FAIL: normal RAM control could not link"
  exit 1
fi
echo "PASS: normal RAM control linked"
set +e
arm-none-eabi-gcc "${FLAGS[@]}" "$WORK/overflow.c" -o "$WORK/overflow.elf" \
  > "$EVIDENCE_DIR/overflow.log" 2>&1
RC=$?
set -e

if [ "$RC" -eq 0 ]; then
  echo "FAIL: link unexpectedly succeeded with 128 KiB static array"
  exit 1
fi
if grep -qiE "will not fit|region .* overflow|overflowed|section .* overlaps" \
   "$EVIDENCE_DIR/overflow.log"; then
  echo "PASS: linker rejected oversize RAM (exit=$RC), message:"
  grep -iE "will not fit|overflow|overlaps" "$EVIDENCE_DIR/overflow.log" | head -3
  "$PYTHON" - "$LD" "$EVIDENCE_DIR" "$SCRIPT_DIR/test_ram_overflow.sh" "$RC" <<'PY'
import datetime, hashlib, json, pathlib, subprocess, sys
linker, evidence, script = map(pathlib.Path, sys.argv[1:4])
hash_file = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
result = {
    'pass': True, 'author': 'yggdts <yggdts2024@163.com>',
    'source_commit': '960261d', 'timestamp_utc': datetime.datetime.now(datetime.timezone.utc).isoformat(),
    'compiler': subprocess.check_output(['arm-none-eabi-gcc', '--version'], text=True).splitlines()[0],
    'linker_script': str(linker), 'linker_sha256': hash_file(linker),
    'test_sha256': hash_file(script), 'control_exit_code': 0, 'overflow_exit_code': int(sys.argv[4]),
    'logs': {name: hash_file(evidence / name) for name in ['control.log', 'overflow.log']},
}
(evidence / 'result.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
PY
  exit 0
fi
echo "FAIL: linker failed (exit=$RC) but not with an overflow diagnostic:"
head -5 "$EVIDENCE_DIR/overflow.log"
exit 1
