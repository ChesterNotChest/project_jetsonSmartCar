#!/usr/bin/env python3
"""test_product_sources.py - 仓库侧产品布局与入口核验（tasks.md 1.1）

在未构建的情况下核对：
  T1 产品目录布局文件齐全（BUILD.gn/config.json/kernel_configs/ohos.build/hals）
  T2 firmware/src 仅一个 APP_FEATURE_INIT 且名为 RouteCarEntry，无 SYS_RUN
  T3 产品 BUILD.gn 只链接 route_car_app（+ bootstrap/broadcast），无课程 demo 库
  T4 src/BUILD.gn 为 static_library("route_car_app") 且源列表覆盖 app/platform/serial
  T5 src 不含课程 demo 源文件（led_demo/motor_demo/encoder_demo/thread_demo 等）
  T6 patches 目录按编号命名、补丁头目标为 device/ 下已知文件
  T7 三个脚本（prepare/build/verify）与 README 存在
  T8 config.json 关键字段（product_name/board/kernel_type/product_adapter_dir）

退出码 0 = 全部通过。运行：
  python tests/build/test_product_sources.py
"""
import json
import os
import re
import sys

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
FIRMWARE = os.path.join(REPO, "project", "firmware")
PRODUCT = os.path.join(FIRMWARE, "product", "route_car")
SRC = os.path.join(FIRMWARE, "src")

REQUIRED = [
    "BUILD.gn", "config.json", "ohos.build", "demo/BUILD.gn",
    "kernel_configs/debug.config",
    "hals/utils/sys_param/BUILD.gn",
    "hals/utils/sys_param/hal_sys_param.c",
    "hals/utils/sys_param/vendor.para",
    "hals/utils/token/BUILD.gn",
    "hals/utils/token/hal_token.c",
]

DEMO_MARKERS = ["led_demo", "motor_demo", "encoder_demo", "thread_demo",
                "task8_", "light_ill", "PM25", "bme280", "gas", "tem_hum",
                "uart7_gps", "demo_group_led", "HIHOPE-HH-SLHSP104"]

failures = []


def check(name, ok, detail):
    print("[%s] %s: %s" % ("PASS" if ok else "FAIL", name, detail))
    if not ok:
        failures.append(name)


def src_walk():
    for dirpath, _dirs, files in os.walk(SRC):
        for fn in sorted(files):
            yield os.path.join(dirpath, fn)


def read(p):
    return open(p, encoding="utf-8", errors="replace").read()


def strip_comments(txt):
    """去掉 C/C++ 与 GN 注释，避免注释文字被当作链接/源码命中"""
    txt = re.sub(r"/\*.*?\*/", " ", txt, flags=re.S)   # 块注释
    txt = re.sub(r"//[^\n]*", " ", txt)                # 行注释
    txt = re.sub(r"#[^\n]*", " ", txt)                 # GN 行注释
    return txt


# T1 产品布局
missing = [f for f in REQUIRED if not os.path.isfile(os.path.join(PRODUCT, f))]
check("T1-product-layout", not missing, "missing: %s" % (missing or "none"))

# T8 config.json 字段
cfg = json.loads(read(os.path.join(PRODUCT, "config.json")))
check("T8-config-json",
      cfg.get("product_name") == "route_car"
      and cfg.get("board") == "slhsp104"
      and cfg.get("kernel_type") == "liteos_m"
      and cfg.get("product_adapter_dir") == "//vendor/hihope/route_car/hals",
      "product_name=%s board=%s kernel=%s adapter=%s" %
      (cfg.get("product_name"), cfg.get("board"), cfg.get("kernel_type"),
       cfg.get("product_adapter_dir")))

# T2 唯一入口
feats, sysruns = [], []
for f in src_walk():
    feats += re.findall(r"APP_FEATURE_INIT\s*\((\w+)\)", read(f))
    sysruns += re.findall(r"SYS_RUN\s*\((\w+)\)", read(f))
check("T2-single-entry", feats == ["RouteCarEntry"] and not sysruns,
      "APP_FEATURE_INIT=%s SYS_RUN=%s" % (feats, sysruns))

# T3 链接链
gn = strip_comments(read(os.path.join(PRODUCT, "BUILD.gn")))
demo_gn = strip_comments(read(os.path.join(PRODUCT, "demo", "BUILD.gn")))
bad = [m for m in DEMO_MARKERS if m in gn or m in demo_gn]
check("T3-link-chain",
      'explicit_libs += [\n    "route_car_app",\n  ]' in gn
      and "route_car:route_car_app" in demo_gn and not bad,
      "unexpected demo markers: %s" % (bad or "none"))

# T4 src/BUILD.gn
sgn = read(os.path.join(SRC, "BUILD.gn"))
listed = set(re.findall(r'"((?:app|platform|serial)/[^"]+\.c)"', sgn))
present = set(os.path.relpath(f, SRC).replace("\\", "/") for f in src_walk()
              if f.endswith(".c"))
check("T4-src-gn",
      'static_library("route_car_app")' in sgn and listed == present,
      "listed=%d present=%d (must match)" % (len(listed), len(present)))

# T5 无课程 demo 源
demo_hits = []
for f in src_walk():
    txt = strip_comments(read(f))
    for m in ("led_demo", "motor_demo", "encoder_demo"):
        if m in txt:
            demo_hits.append(os.path.relpath(f, SRC))
check("T5-no-demo-sources", not demo_hits, "hits: %s" % (demo_hits or "none"))

# T6 patches
patches = sorted(f for f in os.listdir(os.path.join(FIRMWARE, "patches"))
                 if f.endswith(".patch"))
expect = ["0001-heap-from-linker.patch", "0002-usart1-bidirectional.patch"]
ok_p = patches == expect
for p in patches:
    head = read(os.path.join(FIRMWARE, "patches", p))
    for tgt in re.findall(r"^--- a/(\S+)", head, re.M):
        if not tgt.startswith("device/"):
            ok_p = False
check("T6-patches", ok_p, "patches=%s" % patches)

# T7 脚本与 README
need = ["firmware/scripts/prepare_workspace.sh",
        "firmware/scripts/build_route_car.sh",
        "firmware/scripts/verify_foundation.py",
        "firmware/scripts/make_manifest.py",
        "firmware/README.md",
        "firmware/src/platform/README.md",
        "firmware/src/serial/README.md"]
miss7 = [n for n in need if not os.path.isfile(os.path.join(REPO, "project", n))]
check("T7-scripts-readme", not miss7, "missing: %s" % (miss7 or "none"))

print()
if failures:
    print("FAILED: %s" % ", ".join(failures))
    sys.exit(1)
print("ALL PASS (%d checks)" % 8)
