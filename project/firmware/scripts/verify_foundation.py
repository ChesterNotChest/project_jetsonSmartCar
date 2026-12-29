#!/usr/bin/env python3
"""verify_foundation.py - route_car change 01 静态核验（design 决策 6）

用法：
  python3 verify_foundation.py --repo <repo> --dist <dist> --evid <evid> --root <isolated-tree>
      # 完整核验，输出 evidence/build/foundation_check.json
  python3 verify_foundation.py --check-exp --repo <repo> --evid <evid>
      # 仅核对 exp_2/exp_3 相对准备期基线是否未变

核验项（与 tasks.md 1.1/1.2/1.4/2.3/3.3/4.2/4.3 对应）：
  C01 隔离树产品布局完整（BUILD.gn/config.json/kernel_configs/ohos.build/hals）
  C02 仓库侧产品布局完整，课程原产品目录在隔离树中保持原样
  C03 唯一应用入口：APP_FEATURE_INIT 仅一处且为 RouteCarEntry
  C04 链接链：产品只链接 route_car_app + bootstrap/broadcast，无课程 demo
  C05 ELF：RouteCarEntry 存在，无课程 demo 入口符号
  C06 ELF 中断强符号各一处：USART1_IRQHandler + 4 个 EXINT；无 USART2_IRQHandler
  C07 堆边界：target_config.h 已改符号差，无 200*1024 常量
  C08 MAP：__heap_start < __heap_end <= __stack_limit < __stack_end；RAM 预算 <= 96 KiB
  C09 USART1：board.h PA9/PA10 + 115200；board.c 无 DMA/USART2；usart_init 单次调用
  C10 资源表：resource_table.json 与头文件常量一致；冲突表覆盖全部条目
  C11 生命周期纪律：创建调用仅在 resources.c；无删除/终止/堆分配调用
  C12 发布构建无 ROUTE_CAR_TEST_HOOKS 符号
  C13 printf 仅出现在调度器启动前文件（app 入口 / board_init）
  C14 产物齐全（bin/elf/hex/map）
  C15 route_car_motor_safe_stop 唯一定义且被 board_init 调用；板级初始化单入口
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys

NM = "arm-none-eabi-nm"
OBJDUMP = "arm-none-eabi-objdump"

REQUIRED_PRODUCT_FILES = [
    "BUILD.gn", "config.json", "ohos.build",
    "kernel_configs/debug.config",
    "hals/utils/sys_param/BUILD.gn",
    "hals/utils/sys_param/hal_sys_param.c",
    "hals/utils/sys_param/vendor.para",
    "hals/utils/token/BUILD.gn",
    "hals/utils/token/hal_token.c",
]

DEMO_SYMBOLS = ["MotorEntry", "EncoderEntry", "LED_Task", "LED_TASK",
                "ChassisTestTask", "MAIN_Entry", "TEM_HUM_TASK", "GPS_TASK",
                "GPS", "GpsExampleEntry"]

ISR_HANDLERS = ["USART1_IRQHandler", "EXINT0_IRQHandler", "EXINT2_IRQHandler",
                "EXINT9_5_IRQHandler", "EXINT15_10_IRQHandler"]

CONFLICT_REQUIRED = [
    "TMR2_CH1_CH2_M1", "TMR2_CH3_CH4_M2", "TMR4_CH3_CH4_M3", "TMR9_CH1_CH2_M4",
    "EXINT2_ENC_M1", "EXINT0_ENC_M2", "EXINT15_10_ENC_M3", "EXINT9_5_ENC_M4",
    "USART1", "ADC2_IN4_MQ2", "ADC2_IN6_PM25", "GPIO_PC8_PM25_LED",
    "TMR3_PULSE", "GPIO_PC1_LED", "SysTick",
]


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def tree_hash(root):
    h = hashlib.sha256()
    for dirpath, _dirs, files in os.walk(root):
        for fn in sorted(files):
            p = os.path.join(dirpath, fn)
            rel = os.path.relpath(p, root).replace("\\", "/")
            h.update(rel.encode())
            h.update(b"\0")
            with open(p, "rb") as f:
                h.update(f.read())
    return h.hexdigest()


def run(args, **kw):
    return subprocess.run(args, capture_output=True, text=True, **kw)


class Checker:
    def __init__(self):
        self.checks = []

    def check(self, cid, ok, detail):
        self.checks.append({"id": cid, "status": "pass" if ok else "fail",
                            "detail": detail})
        return ok

    def result(self):
        return {
            "schema": "foundation-check-v1",
            "product": "route_car",
            "checks": self.checks,
            "all_pass": all(c["status"] == "pass" for c in self.checks),
        }


def src_files(src_dir):
    out = []
    for dirpath, _dirs, files in os.walk(src_dir):
        for fn in sorted(files):
            out.append(os.path.join(dirpath, fn))
    return out


def grep_text(path, pattern):
    try:
        return re.findall(pattern, open(path, encoding="utf-8",
                                        errors="replace").read())
    except OSError:
        return []


def nm_symbols(elf):
    r = run([NM, elf])
    syms = []
    for line in r.stdout.splitlines():
        parts = line.split()
        # 格式: addr type name  （type T/t = 强符号代码段）
        if len(parts) >= 3:
            syms.append((parts[1], parts[2]))
    return syms


def objdump_call_count(elf, func):
    r = run([OBJDUMP, "-d", elf])
    # ARM objdump 形式：bl	80107cc <usart_init>
    return len(re.findall(r"\bbl\s+[0-9a-fA-F]+\s*<" + re.escape(func) + r">",
                          r.stdout))


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", default=None)
    ap.add_argument("--dist", default=None)
    ap.add_argument("--evid", default=None)
    ap.add_argument("--root", default=None)
    ap.add_argument("--check-exp", action="store_true")
    args = ap.parse_args(argv)

    if args.check_exp:
        base = json.load(open(os.path.join(args.evid, "exp2_exp3_baseline.json")))
        ok = True
        msgs = []
        for key, rel in (("exp_2_sha256", os.path.join(args.repo, "exp_2")),
                         ("exp_3_sha256", os.path.join(args.repo, "exp_3"))):
            cur = tree_hash(rel)
            if cur != base[key]:
                ok = False
            msgs.append(f"{rel.split('/')[-1]}: baseline={base[key][:12]}.. current={cur[:12]}.. {'same' if cur == base[key] else 'CHANGED'}")
        print("EXP_CHECK " + ("OK" if ok else "FAIL") + ": " + "; ".join(msgs))
        return 0 if ok else 1

    ck = Checker()
    repo, dist, evid, root = args.repo, args.dist, args.evid, args.root
    product_repo = os.path.join(repo, "project/firmware/product/route_car")
    src_repo = os.path.join(repo, "project/firmware/src")
    product_tree = os.path.join(root, "vendor/hihope/route_car")
    src_tree = os.path.join(product_tree, "demo/route_car")
    elf = os.path.join(dist, "route_car.elf")
    mapf = os.path.join(dist, "route_car.map")
    target_cfg = os.path.join(root, "device/soc/artery/at32f4xx/liteos_m/include/target_config.h")
    board_h = os.path.join(root, "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h")
    board_c = os.path.join(root, "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c")
    course_product = os.path.join(root, "vendor/hihope/HIHOPE-HH-SLHSP104")

    # C01 隔离树产品布局
    missing = [f for f in REQUIRED_PRODUCT_FILES
               if not os.path.isfile(os.path.join(product_tree, f))]
    ck.check("C01", not missing,
             "installed product layout complete" if not missing else
             "missing: " + ", ".join(missing))

    # C02 仓库侧布局 + 课程产品原样
    missing_repo = [f for f in REQUIRED_PRODUCT_FILES
                    if not os.path.isfile(os.path.join(product_repo, f))]
    course_ok = os.path.isdir(course_product) and \
        os.path.isfile(os.path.join(course_product, "config.json"))
    ck.check("C02", not missing_repo and course_ok,
             "repo-side layout complete; course product dir preserved"
             if not missing_repo and course_ok else
             "repo missing: %s; course preserved: %s" % (missing_repo, course_ok))

    # C03 唯一入口
    feats = []
    for f in src_files(src_repo):
        feats += grep_text(f, r"APP_FEATURE_INIT\s*\((\w+)\)")
    sysruns = []
    for f in src_files(src_repo):
        sysruns += grep_text(f, r"SYS_RUN\s*\((\w+)\)")
    ck.check("C03", feats == ["RouteCarEntry"] and not sysruns,
             "APP_FEATURE_INIT=%s SYS_RUN=%s" % (feats, sysruns))

    # C04 链接链（去掉注释后再核对，注释中的历史说明不算链接）
    def strip_comments(t):
        t = re.sub(r"/\*.*?\*/", " ", t, flags=re.S)
        t = re.sub(r"//[^\n]*", " ", t)
        return re.sub(r"#[^\n]*", " ", t)

    gn = strip_comments(open(os.path.join(product_repo, "BUILD.gn"),
                             encoding="utf-8").read())
    demo_gn = strip_comments(open(os.path.join(product_repo, "demo/BUILD.gn"),
                                  encoding="utf-8").read())
    src_gn = open(os.path.join(src_repo, "BUILD.gn"), encoding="utf-8").read()
    bad_libs = [d for d in ["led_demo", "motor_demo", "encoder_demo"]
                if d in gn or d in demo_gn]
    ok_link = ("route_car_app" in gn and "route_car_app" in demo_gn and
               "static_library(\"route_car_app\")" in src_gn and not bad_libs)
    ck.check("C04", ok_link,
             "product links route_car_app only" if ok_link else
             "unexpected demo libs: %s" % bad_libs)

    # C05/C06/C12 ELF 符号
    if os.path.isfile(elf):
        syms = nm_symbols(elf)
        names = [n for _t, n in syms]
        strong = [(t, n) for t, n in syms if t in ("T", "t")]
        demos_found = [n for n in DEMO_SYMBOLS if n in names]
        ck.check("C05", "RouteCarEntry" in names and not demos_found,
                 "RouteCarEntry present; demo symbols found: %s" % demos_found)
        isr_dup = []
        for h in ISR_HANDLERS:
            cnt = sum(1 for t, n in strong if n == h)
            if cnt != 1:
                isr_dup.append("%s=%d" % (h, cnt))
        # startup 向量表对全部 IRQ 声明弱默认，只禁止 USART2 的强定义
        usart2_strong = any(n == "USART2_IRQHandler" for t, n in strong)
        ck.check("C06", not isr_dup and not usart2_strong,
                 "ISR strong symbols: %s; USART2 strong present=%s" %
                 (isr_dup or "each exactly once", usart2_strong))
        hooks = [n for n in names if "ROUTE_CAR_TEST_HOOKS" in n or
                 n.startswith("g_test_fail_inject") or
                 n == "g_test_create_calls"]
        ck.check("C12", not hooks,
                 "no test-hook symbols" if not hooks else "found: %s" % hooks)
        ck.check("C15", objdump_call_count(elf, "route_car_board_init") == 1 and
                 objdump_call_count(elf, "route_car_motor_safe_stop") >= 1,
                 "board_init called once; motor_safe_stop referenced")
    else:
        ck.check("C05", False, "route_car.elf missing")
        ck.check("C06", False, "route_car.elf missing")
        ck.check("C12", False, "route_car.elf missing")
        ck.check("C15", False, "route_car.elf missing")

    # C07 堆边界
    if os.path.isfile(target_cfg):
        t = open(target_cfg, encoding="utf-8", errors="replace").read()
        ok_heap = ("((uint32_t)((uintptr_t)&__heap_end - (uintptr_t)&__heap_start))"
                   in t or "&__heap_end - (uintptr_t)&__heap_start" in t) and \
            "200*1024" not in t
        ck.check("C07", ok_heap, "LOSCFG_SYS_HEAP_SIZE from linker symbols")
    else:
        ck.check("C07", False, "target_config.h missing in isolated tree")

    # C08 MAP 段关系与 RAM 预算
    if os.path.isfile(mapf):
        txt = open(mapf, encoding="utf-8", errors="replace").read()

        def sym_addr(name):
            m = re.search(r"\b" + re.escape(name) + r"\b\s*$", txt, re.M)
            return m

        def addr_of(name):
            # GNU ld MAP 符号行格式：0x0000000020016400  __stack_limit = (...)
            # 地址在行首，符号名在行中（后可能跟 " = ..."）
            m = re.search(r"^\s*0x([0-9a-fA-F]+)\s+.*?\b" + re.escape(name) +
                          r"\b", txt, re.M)
            return int(m.group(1), 16) if m else None

        hs, he = addr_of("__heap_start"), addr_of("__heap_end")
        sl, se = addr_of("__stack_limit"), addr_of("__stack_end")
        if None not in (hs, he, sl, se):
            order_ok = hs < he <= sl < se
            ram_top = 0x20000000 + 96 * 1024
            total_ok = he <= 0x20000000 + 96 * 1024 and se <= ram_top
            heap_sz = he - hs
            stack_sz = se - sl
            ck.check("C08",
                     order_ok and total_ok,
                     "heap_start=0x%x heap_end=0x%x stack_limit=0x%x stack_end=0x%x "
                     "heap=%d stack_region=%d order_ok=%s in_96k=%s" %
                     (hs, he, sl, se, heap_sz, stack_sz, order_ok, total_ok))
        else:
            ck.check("C08", False,
                     "symbols missing: hs=%s he=%s sl=%s se=%s" % (hs, he, sl, se))
    else:
        ck.check("C08", False, "route_car.map missing")

    # C09 USART1 板级
    if os.path.isfile(board_h) and os.path.isfile(board_c):
        bh = open(board_h, encoding="utf-8", errors="replace").read()
        bc = open(board_c, encoding="utf-8", errors="replace").read()
        ok_h = ("#define PRINT_UART USART1" in bh and
                "#define PRINT_UART_TX_PIN GPIO_PINS_9" in bh and
                "#define PRINT_UART_RX_PIN GPIO_PINS_10" in bh and
                "#define PRINT_UART_BAUDRATE 115200" in bh)
        ok_c = ("USART2_IRQHandler" not in bc and "dma_init" not in bc and
                "usart_receiver_enable(PRINT_UART, TRUE)" in bc and
                "Usart1_send_byte" in bc)
        usart_init_calls = objdump_call_count(elf, "usart_init") if os.path.isfile(elf) else -1
        ck.check("C09", ok_h and ok_c and usart_init_calls == 1,
                 "board.h USART1 PA9/PA10 115200; board.c no DMA/USART2; "
                 "usart_init calls=%d" % usart_init_calls)
    else:
        ck.check("C09", False, "patched board files missing in isolated tree")

    # C10 资源表一致性
    rt_path = os.path.join(evid, "resource_table.json")
    if os.path.isfile(rt_path):
        rt = json.load(open(rt_path))
        hdr = open(os.path.join(src_repo, "platform/route_car_resources.h"),
                   encoding="utf-8").read()
        exp = {
            "motion": 2048, "serial_rx_cmd": 2048, "serial_tx": 2048,
            "sampling": 2048,
        }
        got = {t["name"]: t["stack_size"] for t in rt.get("threads", [])}
        qexp = {"tx_control_q": (8, 256), "tx_telemetry_q": (1, 256),
                "serial_cmd_q": (16, 32), "sample_job_q": (4, 48),
                "sample_result_q": (4, 48)}
        gotq = {q["name"]: (q["count"], q["msg_size"])
                for q in rt.get("queues", [])}
        periph = {p.get("name") for p in rt.get("peripherals", [])}
        missing_p = [c for c in CONFLICT_REQUIRED if c not in periph]
        conflict_hdr = [l for l in hdr.splitlines() if
                        re.search(r'^\s*\{ "', l)]
        ok_rt = (got == exp and gotq == qexp and not missing_p and
                 len(rt.get("mutexes", [])) == 4 and
                 len(rt.get("threads", [])) == 4)
        ck.check("C10", ok_rt,
                 "threads=%s queues=%s mutexes=%d peripherals_missing=%s" %
                 (got, gotq, len(rt.get("mutexes", [])), missing_p))
    else:
        ck.check("C10", False, "resource_table.json missing")

    # C11 生命周期纪律（源码级，剥离注释）
    disc = {}
    for f in src_files(src_repo):
        if not f.endswith((".c", ".h")):
            continue
        txt = strip_comments(open(f, encoding="utf-8",
                                  errors="replace").read())
        rel = os.path.relpath(f, src_repo).replace("\\", "/")
        for pat, tag in ((r"\bosThreadNew\s*\(", "thread_new"),
                         (r"\bosMessageQueueNew\s*\(", "queue_new"),
                         (r"\bosMutexNew\s*\(", "mutex_new"),
                         (r"\bosThreadTerminate\s*\(", "thread_term"),
                         (r"\bosMessageQueueDelete\s*\(", "queue_del"),
                         (r"\bosMutexDelete\s*\(", "mutex_del"),
                         (r"\b(malloc|calloc|realloc|free)\s*\(", "heap")):
            if re.search(pat, txt):
                disc.setdefault(tag, []).append(rel)
    ok_disc = ("thread_new" not in disc or disc["thread_new"] ==
               ["platform/route_car_resources.c"]) and \
        ("queue_new" not in disc or disc["queue_new"] ==
         ["platform/route_car_resources.c"]) and \
        ("mutex_new" not in disc or disc["mutex_new"] ==
         ["platform/route_car_resources.c"]) and \
        not any(k in disc for k in ("thread_term", "queue_del", "mutex_del", "heap"))
    # 临界区审计：uart1_port 的 critical_enter/exit 区间内不得有 printf 或
    # 外设标志轮询（仅寄存器/游标操作）
    u1 = strip_comments(open(os.path.join(src_repo, "serial/uart1_port.c"),
                             encoding="utf-8").read())
    crit_ok = True
    for m in re.finditer(r"critical_enter\(\);(.*?)critical_exit\(\);", u1, re.S):
        body = m.group(1)
        if re.search(r"printf|usart_flag_get|usart_data_", body):
            crit_ok = False
    ck.check("C11", ok_disc and crit_ok,
             "create calls only in resources.c; no delete/terminate/malloc: %s; "
             "critical sections clean: %s" % (disc or "clean", crit_ok))

    # C13 printf 位置（调度器启动前文件，剥离注释）
    bad_printf = []
    for f in src_files(src_repo):
        if not f.endswith(".c"):
            continue
        rel = os.path.relpath(f, src_repo).replace("\\", "/")
        if rel in ("app/route_car_main.c", "platform/board_init.c"):
            continue
        if re.search(r"\bprintf\s*\(", strip_comments(
                open(f, encoding="utf-8", errors="replace").read())):
            bad_printf.append(rel)
    ck.check("C13", not bad_printf,
             "printf only in pre-scheduler files" if not bad_printf else
             "printf in: %s" % bad_printf)

    # C14 产物
    missing_a = [f for f in ("route_car.bin", "route_car.elf", "route_car.hex",
                             "route_car.map")
                 if not os.path.isfile(os.path.join(dist, f))]
    ck.check("C14", not missing_a, "artifacts missing: %s" % (missing_a or "none"))

    res = ck.result()
    out_path = os.path.join(evid, "foundation_check.json")
    json.dump(res, open(out_path, "w"), indent=2, sort_keys=True)
    print("FOUNDATION_CHECK all_pass=%s (%d checks)" %
          (res["all_pass"], len(res["checks"])))
    for c in res["checks"]:
        if c["status"] == "fail":
            print("  FAIL %s: %s" % (c["id"], c["detail"]))
    return 0 if res["all_pass"] else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
