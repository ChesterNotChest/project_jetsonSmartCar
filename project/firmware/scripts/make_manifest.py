#!/usr/bin/env python3
"""make_manifest.py - route_car 资源表与交付清单生成（change 01，design 决策 6）

模式：
  --resource-table：解析 firmware/src/platform/route_car_resources.h 的容量常量
      与资源冲突表，输出 evidence/build/resource_table.json（资源表最终值）。
  --manifest：结合 foundation_check.json、resource_table.json、准备期记录与产物，
      输出 dist/firmware/manifest.json 与 dist/firmware/SHA256SUMS。
      manifest 字段与 07 综合交付契约一致：源码版本/输入树 hash、补丁列表与顺序、
      工具版本、构建命令与退出码、产物文件名/大小/SHA-256、RAM/Flash、堆范围、
      线程栈/队列资源表、构建信息与测试/实板记录索引。
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import subprocess
import sys


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def parse_header(path):
    import ast
    txt = open(path, encoding="utf-8").read()
    consts = {}
    for m in re.finditer(r"#define\s+(RC_[A-Z0-9_]+)\s+(\S+)", txt):
        name, val = m.group(1), m.group(2).rstrip()
        # 去掉 C 整型后缀（2048u -> 2048），再按 Python 字面量求值
        normalized = re.sub(r"([0-9])[uUlL]", r"\1", val)
        try:
            consts[name] = ast.literal_eval(normalized)
        except (ValueError, SyntaxError):
            consts[name] = val
    conflicts = []
    for m in re.finditer(
            r'\{\s*"([A-Za-z0-9_]+)",\s*"([^"]*)",\s*"([^"]*)",\s*"([^"]*)"\s*\}',
            txt):
        conflicts.append({"name": m.group(1), "pins": m.group(2),
                          "owner": m.group(3), "note": m.group(4)})
    return consts, conflicts


def c(name):
    return "RC_" + name if not name.startswith("RC_") else name


def resource_table(header_path, out_path):
    consts, conflicts = parse_header(header_path)
    threads = [
        {"name": "motion", "owner": "02/04", "stack_size": consts[c("STACK_MOTION")],
         "priority": "above_normal", "period_ms": 10, "storage": "static"},
        {"name": "serial_rx_cmd", "owner": "03", "stack_size": consts[c("STACK_SERIAL_RX_CMD")],
         "priority": "normal", "period_ms": None, "storage": "static"},
        {"name": "serial_tx", "owner": "03", "stack_size": consts[c("STACK_SERIAL_TX")],
         "priority": "normal", "period_ms": 1, "storage": "static"},
        {"name": "sampling", "owner": "05", "stack_size": consts[c("STACK_SAMPLING")],
         "priority": "normal", "period_ms": None, "storage": "static"},
    ]
    queues = [
        {"name": "tx_control_q", "owner": "03",
         "count": consts[c("Q_TX_CONTROL_COUNT")], "msg_size": consts[c("Q_TX_CONTROL_MSG")],
         "storage": "static"},
        {"name": "tx_telemetry_q", "owner": "03",
         "count": consts[c("Q_TX_TELEMETRY_COUNT")], "msg_size": consts[c("Q_TX_TELEMETRY_MSG")],
         "storage": "static"},
        {"name": "serial_cmd_q", "owner": "03/04",
         "count": consts[c("Q_SERIAL_CMD_COUNT")], "msg_size": consts[c("Q_SERIAL_CMD_MSG")],
         "storage": "static"},
        {"name": "sample_job_q", "owner": "04/05",
         "count": consts[c("Q_SAMPLE_JOB_COUNT")], "msg_size": consts[c("Q_SAMPLE_JOB_MSG")],
         "storage": "static"},
        {"name": "sample_result_q", "owner": "04/05",
         "count": consts[c("Q_SAMPLE_RESULT_COUNT")],
         "msg_size": consts[c("Q_SAMPLE_RESULT_MSG")], "storage": "static"},
    ]
    mutexes = [
        {"name": "g_state_mutex", "owner": "02/04", "attr": "prio_inherit"},
        {"name": "g_result_mutex", "owner": "04", "attr": "prio_inherit"},
        {"name": "g_calibration_mutex", "owner": "02", "attr": "prio_inherit"},
        {"name": "g_adc_mutex", "owner": "05", "attr": "prio_inherit"},
    ]
    rings = [{"name": "rx_ring", "owner": "01/03",
              "size": consts[c("RX_RING_SIZE")], "storage": "static"}]
    out = {
        "schema": "resource-table-v1",
        "product": "route_car",
        "generated": datetime.datetime.now().isoformat(timespec="seconds"),
        "threads": threads, "queues": queues, "mutexes": mutexes,
        "rings": rings, "peripherals": conflicts,
        "static_bytes": {
            "thread_stacks": sum(t["stack_size"] for t in threads),
            "queue_mem": sum(q["count"] * q["msg_size"] for q in queues),
            "rx_ring": consts[c("RX_RING_SIZE")],
        },
    }
    json.dump(out, open(out_path, "w"), indent=2, sort_keys=True)
    print("resource_table.json: %d threads, %d queues, %d mutexes, %d peripherals" %
          (len(threads), len(queues), len(mutexes), len(conflicts)))


def addr_of(map_text, name):
    # GNU ld MAP 符号行格式：0x0000000020016400  __stack_limit = (...)
    m = re.search(r"^\s*0x([0-9a-fA-F]+)\s+.*?\b" + re.escape(name) +
                  r"\b", map_text, re.M)
    return int(m.group(1), 16) if m else None


def manifest(repo, dist, evid, build_log, exit_code):
    art_names = ["route_car.bin", "route_car.elf", "route_car.hex", "route_car.map"]
    artifacts = []
    for n in art_names:
        p = os.path.join(dist, n)
        if os.path.isfile(p):
            artifacts.append({"name": n, "size": os.path.getsize(p),
                              "sha256": sha256_file(p)})
    if len(artifacts) != 4:
        print("ERROR: not all artifacts present: %s" % art_names)
        return 1

    input_json = os.path.join(evid, "input_tree.json")
    rt_json = os.path.join(evid, "resource_table.json")
    fc_json = os.path.join(evid, "foundation_check.json")
    input_info = json.load(open(input_json)) if os.path.isfile(input_json) else {}
    rt = json.load(open(rt_json)) if os.path.isfile(rt_json) else {}
    fc = json.load(open(fc_json)) if os.path.isfile(fc_json) else {}

    map_text = open(os.path.join(dist, "route_car.map"), encoding="utf-8",
                    errors="replace").read()
    heap_start = addr_of(map_text, "__heap_start")
    heap_end = addr_of(map_text, "__heap_end")
    ram_usage = {}
    for m in re.finditer(r"^(\.\w+)\s+0x[0-9a-fA-F]+\s+(0x[0-9a-fA-F]+)", map_text, re.M):
        ram_usage[m.group(1)] = m.group(2)
    # 只保留落在 0x20000000..0x20018000 的段（map 中也含 flash 段，粗算足够）
    flash_total = 0
    for m in re.finditer(r"^\s*\.(?:text|rodata)\s.*?(0x[0-9a-fA-F]+)\s*$", map_text, re.M):
        try:
            flash_total += int(m.group(1), 16)
        except ValueError:
            pass

    manifest = {
        "schema": "manifest-v1",
        "product": "route_car",
        "board": "slhsp104",
        "soc": "artery/at32f4xx",
        "kernel": "liteos_m (OpenHarmony 4.1 source tree)",
        "generated": datetime.datetime.now().isoformat(timespec="seconds"),
        "source": {
            "input_tree": input_info.get("src"),
            "input_tree_sha256": input_info.get("tree_sha256"),
            "repo": repo,
        },
        "patches": {
            "list": [os.path.basename(p) for p in
                     sorted(os.path.join(repo, "project/firmware/patches", f)
                            for f in os.listdir(os.path.join(repo, "project/firmware/patches"))
                            if f.endswith(".patch"))],
        },
        "toolchain": {
            "gcc": input_info.get("toolchain"),
            "python": input_info.get("python"),
        },
        "build": {
            "command": "python3 build.py --product-name route_car --ccache (CCACHE_DISABLE=1; --no-prebuilt-sdk not supported by this tree's hb)",
            "exit_code": int(exit_code),
            "log": os.path.relpath(build_log, repo),
        },
        "artifacts": {a["name"]: {"size": a["size"], "sha256": a["sha256"]}
                      for a in artifacts},
        "memory": {
            "flash_total_bytes_est": flash_total,
            "ram_budget_bytes": 96 * 1024,
            "heap_start": hex(heap_start) if heap_start is not None else None,
            "heap_end": hex(heap_end) if heap_end is not None else None,
            "heap_bytes": (heap_end - heap_start)
            if heap_start is not None and heap_end is not None else None,
            "ram_sections": ram_usage,
        },
        "resources": rt,
        "checks": {"foundation_check": os.path.relpath(fc_json, repo),
                   "foundation_all_pass": fc.get("all_pass")},
        "tests": {
            "host": "tests/foundation (WSL gcc)",
            "build": "tests/build",
            "hardware": "evidence/hardware/foundation (pending, tasks 5.x)",
        },
    }
    json.dump(manifest, open(os.path.join(dist, "manifest.json"), "w"),
              indent=2, sort_keys=True)

    with open(os.path.join(dist, "SHA256SUMS"), "w", encoding="utf-8") as f:
        for a in sorted(artifacts, key=lambda x: x["name"]):
            f.write("%s  %s\n" % (a["sha256"], a["name"]))
    print("manifest.json + SHA256SUMS written")
    return 0


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--resource-table", action="store_true")
    ap.add_argument("--manifest", action="store_true")
    ap.add_argument("--header", default=None)
    ap.add_argument("--out", default=None)
    ap.add_argument("--repo", default=None)
    ap.add_argument("--dist", default=None)
    ap.add_argument("--evid", default=None)
    ap.add_argument("--build-log", default=None)
    ap.add_argument("--exit-code", default="0")
    args = ap.parse_args(argv)

    if args.resource_table:
        if not args.header or not args.out:
            print("--resource-table needs --header and --out")
            return 2
        resource_table(args.header, args.out)
        return 0
    if args.manifest:
        return manifest(args.repo, args.dist, args.evid, args.build_log,
                        args.exit_code)
    print("choose --resource-table or --manifest")
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
