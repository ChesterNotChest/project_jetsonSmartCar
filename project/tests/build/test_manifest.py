#!/usr/bin/env python3
"""test_manifest.py - dist/firmware/manifest.json 与 SHA256SUMS 一致性核验
（tasks.md 4.1 "产物与 manifest 校验用例"）

在构建完成后运行：
  python tests/build/test_manifest.py
核对：
  M1 dist/firmware 四个产物（bin/elf/hex/map）齐全且非空
  M2 SHA256SUMS 与产物实际哈希一致
  M3 manifest.json 的 artifacts 哈希/大小与产物一致
  M4 manifest 的输入树 hash / 补丁顺序 / 工具版本字段齐全
  M5 resource_table.json 与 foundation_check.json 存在且 foundation all_pass
  M6 manifest 的 heap 范围与 foundation_check C08 记录一致
"""
import hashlib
import json
import os
import sys

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
DIST = os.path.join(REPO, "project", "dist", "firmware")
EVID = os.path.join(REPO, "project", "evidence", "build")

failures = []


def check(name, ok, detail):
    print("[%s] %s: %s" % ("PASS" if ok else "FAIL", name, detail))
    if not ok:
        failures.append(name)


def sha256(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for c in iter(lambda: f.read(1 << 20), b""):
            h.update(c)
    return h.hexdigest()


arts = ["route_car.bin", "route_car.elf", "route_car.hex", "route_car.map"]
miss = [a for a in arts if not os.path.isfile(os.path.join(DIST, a))
        or os.path.getsize(os.path.join(DIST, a)) == 0]
check("M1-artifacts", not miss, "missing/empty: %s" % (miss or "none"))

if os.path.isfile(os.path.join(DIST, "SHA256SUMS")):
    sums = {}
    for line in open(os.path.join(DIST, "SHA256SUMS")):
        h, n = line.split()
        sums[n] = h
    bad = [a for a in arts if sums.get(a) != sha256(os.path.join(DIST, a))]
    check("M2-sha256sums", set(sums) == set(arts) and not bad,
          "mismatch: %s" % (bad or "none"))
else:
    check("M2-sha256sums", False, "SHA256SUMS missing")

mp = os.path.join(DIST, "manifest.json")
if os.path.isfile(mp):
    m = json.load(open(mp))
    art_ok = all(m["artifacts"][a]["sha256"] == sha256(os.path.join(DIST, a))
                 and m["artifacts"][a]["size"] ==
                 os.path.getsize(os.path.join(DIST, a)) for a in arts)
    fields_ok = bool(m.get("source", {}).get("input_tree_sha256")) and \
        bool(m.get("patches", {}).get("list")) and \
        bool(m.get("toolchain", {}).get("gcc")) and \
        "exit_code" in m.get("build", {}) and m["build"]["exit_code"] == 0
    check("M3-artifacts-json", art_ok, "artifact hashes/sizes in manifest")
    check("M4-manifest-fields", fields_ok,
          "tree=%s patches=%d gcc=%s exit=%s" %
          (m["source"]["input_tree_sha256"][:12],
           len(m["patches"]["list"]), m["toolchain"]["gcc"],
           m["build"]["exit_code"]))
else:
    check("M3-artifacts-json", False, "manifest.json missing")
    check("M4-manifest-fields", False, "manifest.json missing")

rt = os.path.join(EVID, "resource_table.json")
fc = os.path.join(EVID, "foundation_check.json")
check("M5-evidence",
      os.path.isfile(rt) and os.path.isfile(fc) and
      json.load(open(fc)).get("all_pass") is True,
      "resource_table=%s foundation_check=%s" %
      (os.path.isfile(rt), os.path.isfile(fc)))

if os.path.isfile(mp) and os.path.isfile(fc):
    m = json.load(open(mp))
    fc_json = json.load(open(fc))
    c08 = [c for c in fc_json["checks"] if c["id"] == "C08"]
    if c08 and c08[0]["status"] == "pass":
        detail = c08[0]["detail"]
        import re
        hs = re.search(r"heap_start=(0x[0-9a-f]+)", detail)
        he = re.search(r"heap_end=(0x[0-9a-f]+)", detail)
        mem = m.get("memory", {})
        check("M6-heap-range",
              hs and he and mem.get("heap_start") == hs.group(1) and
              mem.get("heap_end") == he.group(1),
              "manifest heap=%s..%s check=%s..%s" %
              (mem.get("heap_start"), mem.get("heap_end"),
               hs.group(1) if hs else None, he.group(1) if he else None))
    else:
        check("M6-heap-range", False, "C08 not passing")

print()
if failures:
    print("FAILED: %s" % ", ".join(failures))
    sys.exit(1)
print("ALL PASS")
