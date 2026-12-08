# 任务三 LED 最小堆修复报告

## 结果

| 项目 | 值 |
| --- | --- |
| 修复 | `target_config.h:99` 的 `200*1024` 改为链接器差值 |
| 新 BIN | `firmware/course_led_heapfix.bin` |
| 新 BIN 大小 | `148,956` 字节 |
| 新 BIN SHA-256 | `8645ab9ac0b1371fa69f240f32e46da927b99e33e4dc4f86336a943b2f322574` |
| 新 ELF SHA-256 | `c551d486f2070b23054e50b44cdb86a71c1bc2e2c40bbbcd3c4e6fe7af460674` |
| 新 HEX SHA-256 | `01351a93a5083f0144428c458d7529ecd1fe984c05a6accbea6a9c4bab8a099b` |
| 构建 | 成功，退出码 `0`，耗时 `0:00:20`，编译器 error/warning 均为 `0` |
| 硬件操作 | 无（未烧录、未复位、未读写串口） |

修复只改隔离树中的一个宏，课程原附件和 `~/ohos` 未改：

```diff
-#define LOSCFG_SYS_HEAP_SIZE                                200*1024
+#define LOSCFG_SYS_HEAP_SIZE                                ((UINTPTR)(&__heap_end) - (UINTPTR)(&__heap_start))
```

补丁：`course_build/patches/0001-liteos-heap-size-from-linker.patch`（`-1/+1`）。

## 为什么修

修复前固定 `200*1024 = 0x32000`，从 `__heap_start=0x20001cf0` 起算，堆终点为 `0x20033cf0`：

- 越过 `__heap_end=0x20016000`：`0x1dcf0 = 122,096` 字节；
- 越过 96 KiB RAM 顶端 `0x20018000`：`0x1bcf0 = 113,904` 字节；
- `OsMemSystemInit` 实际用 `0x32000` 初始化，池末尾节点写在 `0x20033ce8/0x20033cec`，已在 RAM 外。

修复后堆大小由链接边界决定：

```text
__heap_start = 0x20001cf0
__heap_end   = 0x20016000
heap size    = 0x14310 = 82,704 bytes
pool end     = 0x20016000
end node     = 0x20015ff8 / 0x20015ffc
```

`__heap_lenth` 符号也是 `0x14310`；池终点和末尾节点均在 `__heap_end`、`__stack_limit=0x20016400` 和 RAM 顶端 `0x20018000` 之内。

## 反汇编证据

`OsMemSystemInit`（`0x08007c20`）现在直接读取两个链接符号并相减：

```text
8007c22: ldr r0, [pc]   ; 0x20001cf0  (__heap_start)
8007c24: ldr r2, [pc]   ; 0x20016000  (__heap_end)
8007c2a: subs r2, r2, r0 ; r2 = 0x14310
8007c2e: mov r1, r2
8007c34: bl  LOS_MemInit ; pool=0x20001cf0, size=0x14310
```

反汇编中已没有 `0x32000/204800` 常量。`LOS_MemInit`（`0x08007368`）接收该大小后：

```text
80073c0: subs r5, #8
80073c6: add.w r8, r4, r5       ; r8 = 0x20001cf0 + 0x14308 = 0x20015ff8
80073de: str.w r9, [r4, r5]     ; 末尾节点 0x20015ff8
80073e2: str.w r3, [r8, #4]     ; 0x20015ffc
```

`within __heap_end: True`、`within RAM end 0x20018000: True`，见 `logs/course_led_heapfix.end-check.log`。

LED 相关符号地址未变：

```text
LED_Task      0x0800232c
bsp_led_init  0x08002274
bsp_led_on    0x080022b4
bsp_led_off   0x080022f0
osDelay       0x08003086
```

`LED_Task` 仍是 `bsp_led_on → printf("led on") → osDelay(500) → bsp_led_off → printf("led off") → osDelay(500)` 循环。

## 与已有 BIN 的差别

两个历史 BIN 都保留、未覆盖：

| 版本 | 大小 | SHA-256 | 与 heapfix 的差异 |
| --- | ---: | --- | --- |
| 修复前课程版 `course_led.bin` | 148,780 | `d767fc05dcc9ab8c4e4c80af68e4e74d4f8d8738a73fbb87a16ac60bcb45e427` | 新镜像 +176 字节；公共部分有 116,383 字节不同（布局/堆初始化变化）；LED/PC1 符号地址不变 |
| 旧 `car_led.bin` | 135,320 | `0427f3e79113a8ae94712ce34cb1f285fa71fac54a13597a69badba33733656c` | 新镜像 +13,636 字节；来自不同 vendor/device 构建，不是一行补丁差异 |

如果你说的“已实机闪灯版本”是修复前的课程版 `course_led.bin`，那么关键变化就是：堆初始化从固定 `0x32000` 改为 `0x14310`，池末尾从 `0x20033ce8` 收回到 `0x20015ff8`；LED 任务和 PC1 逻辑未改。若是旧 `car_led.bin`，两者是不同构建树，不能按单行补丁比较。

## 产物与日志

```text
firmware/course_led_heapfix.bin
firmware/course_led_heapfix.elf
firmware/course_led_heapfix.hex
course_build/patches/0001-liteos-heap-size-from-linker.patch
course_build/scripts/12_apply_heapfix.py
course_build/scripts/13_heapfix_inspect.sh
course_build/scripts/14_heap_end_check.sh
course_build/scripts/15_copy_heapfix_artifacts.sh
course_build/scripts/16_make_heapfix_patch.py
course_build/scripts/17_compare_heapfix.py
logs/course_led_heapfix.build.log
logs/course_led_heapfix.verify.log
logs/course_led_heapfix.end-check.log
logs/course_led_heapfix.diff.txt
logs/course_led_heapfix.check.json
```

## 最小复现

在隔离树中：

```bash
# 1. 应用单行修改（脚本会校验原始 hash，避免重复/误改）
python3 /mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/scripts/12_apply_heapfix.py

# 2. 强制内核对象重新编译。首次增量构建只重链、没有重编 los_memory.o，
#    因此必须删除内核对象缓存，确保新宏进入镜像。
rm -rf /home/chest/ohos-task3-course/out/slhsp104/HIHOPE-HH-SLHSP104/obj/kernel/liteos_m
rm -f  /home/chest/ohos-task3-course/out/slhsp104/HIHOPE-HH-SLHSP104/libs/libkernel.a

# 3. 重新编译
bash /mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/scripts/02_build_course.sh \
  /home/chest/task3-led-artifacts/logs/<new-log-name>.log

# 4. 静态核验
bash /mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/scripts/13_heapfix_inspect.sh \
  /mnt/e/project_jetsonSmartCar/exp_2/task3/logs/course_led_heapfix.verify.log
bash /mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/scripts/14_heap_end_check.sh
```

也可以直接应用补丁：

```bash
cd /home/chest/ohos-task3-course
patch -p1 < /mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/patches/0001-liteos-heap-size-from-linker.patch
```

## 边界

- `course_led_heapfix.bin` 只做了主机侧构建、符号、反汇编和边界检查，**未烧录、未上板**。
- 原始课程附件、`~/ohos`、`course_led.bin`、`car_led.bin` 均未修改或覆盖。
- 未做引脚扩展调查；没有改变 LED/PC1 逻辑。
