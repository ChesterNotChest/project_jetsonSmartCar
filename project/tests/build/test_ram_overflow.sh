#!/usr/bin/env bash
# test_ram_overflow.sh - 堆/RAM 超限链接阻断测试（tasks.md 4.2 / spec
# "资源超限链接阻断" 场景）
#
# 用真实的 AT32F403AxC_FLASH.ld（96 KiB RAM）链接一个静态数组超过 RAM 上限的
# 目标文件，断言链接器以非零退出码失败并输出 region overflow 类信息——
# 即固定线程栈/队列/静态缓冲使 RAM 或堆边界超限时，构建不产出可烧录镜像。
#
# 用法：
#   bash test_ram_overflow.sh                     # 链接脚本取自 OHOS_SRC 或默认树
#   ROOT=$HOME/ohos-route-car bash test_ram_overflow.sh   # 取自隔离树
set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# 定位链接脚本：隔离树优先，其次源码树
LD=""
for base in "${ROOT:-$HOME/ohos-route-car}" "$HOME/ohos" "$HOME/openharmony4.1"; do
  [ -n "$base" ] || continue
  if [ -f "$base/device/soc/artery/at32f4xx/liteos_m/startup/AT32F403AxC_FLASH.ld" ]; then
    LD="$base/device/soc/artery/at32f4xx/liteos_m/startup/AT32F403AxC_FLASH.ld"
    break
  fi
done
if [ -z "$LD" ]; then
  echo "ERROR: AT32F403AxC_FLASH.ld not found (set ROOT or OHOS_SRC)"
  exit 2
fi
echo "linker script: $LD"

# 超大静态数组（128 KiB）：越过 96 KiB RAM 区域上限，链接必然失败
cat > "$WORK/overflow.c" <<'EOF'
#include <stdint.h>
static volatile uint8_t giant[128 * 1024]; /* 128 KiB 静态 RAM */
int main(void)
{
    (void)giant[0];
    return 0;
}
EOF

set +e
arm-none-eabi-gcc -mcpu=cortex-m4 -mthumb -nostartfiles -T "$LD" \
  "$WORK/overflow.c" -o "$WORK/overflow.elf" > "$WORK/build.log" 2>&1
RC=$?
set -e

if [ "$RC" -eq 0 ]; then
  echo "FAIL: link unexpectedly succeeded with 128 KiB static array"
  exit 1
fi
if grep -qiE "will not fit|region .* overflow|overflowed|section .* overlaps" \
   "$WORK/build.log"; then
  echo "PASS: linker rejected oversize RAM (exit=$RC), message:"
  grep -iE "will not fit|overflow|overlaps" "$WORK/build.log" | head -3
  exit 0
fi
echo "FAIL: linker failed (exit=$RC) but not with an overflow diagnostic:"
head -5 "$WORK/build.log"
exit 1
