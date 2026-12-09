#!/usr/bin/env python3
"""Stage 1 acceptance: 遍历统计键数。

架构对应任务描述：
  - 表结构在服务端内存里：C 实现的 htab_t（libhashtab.so，ctypes 调用）；
  - 键值对写进数据库的对照表：artifacts/evidence/after/reference_kv.tsv，
    脚本先写对照表、再从同一份表读回写入 C 表；
  - 查询走上层接口：逐键调用 htab_get；
  - 报表按同一份对照算：命中数/值一致数都与 TSV 行数和期望值比较。

除 htab_get 逐键查询外，脚本还用 ctypes 镜像结构直接遍历桶链计数
（遍历脚本自己的统计），并调用 C 侧 htab_count/htab_verify 交叉核对。

用法: python3 -I scripts/hashtab_ffi.py
"""
from __future__ import annotations

import ctypes as C
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EVID = ROOT / "artifacts" / "evidence" / "after"
TSV = EVID / "reference_kv.tsv"
LIB = ROOT / "build" / "accept" / "libhashtab.so"
STAGE1_JSON = EVID / "stage1.json"
SIZE_JSON = EVID / "size.json"

N_KEYS = 64


def parse_header_macros() -> tuple[int, int, int]:
    h = (ROOT / "include" / "hashtab.h").read_text(encoding="utf-8")
    init = int(re.search(r"#define\s+HBUCKETS_INIT\s+(\d+)", h).group(1))
    hmax = int(re.search(r"#define\s+HMAX\s+(\d+)", h).group(1))
    steps = int(re.search(r"#define\s+HTAB_GROW_STEPS\s+(\d+)", h).group(1))
    cap_m = re.search(r"#ifndef\s+HTAB_BUCKET_CAP\s*\n\s*#define\s+HTAB_BUCKET_CAP\s+\(HBUCKETS_INIT\s*<<\s*HTAB_GROW_STEPS\)", h)
    if cap_m:
        cap = init << steps
    else:
        cap_override = re.search(r"#define\s+HTAB_BUCKET_CAP\s+(\d+)", h)
        cap = int(cap_override.group(1)) if cap_override else init << steps
    return init, hmax, cap


def ensure_lib() -> C.CDLL:
    if not LIB.exists():
        LIB.parent.mkdir(parents=True, exist_ok=True)
        cmd = ["gcc", "-std=c11", "-O2", "-fPIC", "-shared",
               f"-I{ROOT / 'include'}", str(ROOT / "src" / "hashtab.c"),
               "-o", str(LIB)]
        print("building", " ".join(cmd))
        subprocess.run(cmd, check=True)
    lib = C.CDLL(str(LIB))
    lib.htab_init.argtypes = [C.c_void_p]
    lib.htab_init.restype = None
    lib.htab_put.argtypes = [C.c_void_p, C.c_int, C.c_int]
    lib.htab_put.restype = C.c_int
    lib.htab_get.argtypes = [C.c_void_p, C.c_int, C.POINTER(C.c_int)]
    lib.htab_get.restype = C.c_int
    lib.htab_grow.argtypes = [C.c_void_p]
    lib.htab_grow.restype = None
    lib.htab_count.argtypes = [C.c_void_p]
    lib.htab_count.restype = C.c_int
    lib.htab_verify.argtypes = [C.c_void_p]
    lib.htab_verify.restype = C.c_int
    lib.htab_bucket_cap.argtypes = []
    lib.htab_bucket_cap.restype = C.c_int
    return lib


def main() -> int:
    EVID.mkdir(parents=True, exist_ok=True)
    init_buckets, hmax, cap = parse_header_macros()

    # 1) 先写“数据库对照表”——这是唯一的期望来源
    rows = [(i, i * 2) for i in range(N_KEYS)]
    TSV.write_text("key\tval\n" + "".join(f"{k}\t{v}\n" for k, v in rows),
                   encoding="utf-8")
    table_rows = []
    with TSV.open(encoding="utf-8") as f:
        header = f.readline()
        assert header.strip() == "key\tval", header
        for line in f:
            k, v = line.split()
            table_rows.append((int(k), int(v)))
    written = len(table_rows)

    # 2) ctypes 镜像 C 结构（布局必须与 include/hashtab.h 完全一致）
    class Hent(C.Structure):
        pass
    Hent._fields_ = [("key", C.c_int), ("val", C.c_int),
                     ("next", C.POINTER(Hent))]

    class Htab(C.Structure):
        _fields_ = [("buckets", C.POINTER(Hent) * cap),
                    ("pool", Hent * hmax),
                    ("used", C.c_int),
                    ("buckets_n", C.c_int)]

    ctypes_size = C.sizeof(Htab)
    symbol_size = None
    if SIZE_JSON.exists():
        symbol_size = json.loads(SIZE_JSON.read_text(encoding="utf-8"))["default"][
            "symbol_size_bytes"]
    size_cross_ok = symbol_size is None or symbol_size == ctypes_size

    lib = ensure_lib()
    assert lib.htab_bucket_cap() == cap, (lib.htab_bucket_cap(), cap)

    t = Htab()
    lib.htab_init(C.byref(t))

    # 3) 从同一份对照表读回，写入服务端内存表
    put_ok = 0
    for k, v in table_rows:
        put_ok += lib.htab_put(C.byref(t), k, v)

    htab_used = lib.htab_count(C.byref(t))
    verify_rc = lib.htab_verify(C.byref(t))

    # 4) 走上层接口 htab_get 逐键查询并与对照表核对
    get_hits = 0
    value_matches = 0
    for k, expect_v in table_rows:
        out = C.c_int(-1)
        found = lib.htab_get(C.byref(t), k, C.byref(out))
        if found:
            get_hits += 1
            if out.value == expect_v:
                value_matches += 1

    # 5) 遍历脚本自己的统计：沿 ctypes 镜像的桶链走一遍
    py_nodes = 0
    py_keys = set()
    chain_cycle = False
    for i in range(t.buckets_n):
        e = t.buckets[i]
        hops = 0
        while bool(e):
            py_nodes += 1
            py_keys.add(e.contents.key)
            e = e.contents.next
            hops += 1
            if hops > N_KEYS + 1:
                chain_cycle = True
                break
        if chain_cycle:
            break
    ref_keys = {k for k, _ in table_rows}
    py_set_equal = py_keys == ref_keys

    counts_equal = (written == put_ok == htab_used == get_hits
                    == value_matches == py_nodes == N_KEYS)
    passed = (counts_equal and verify_rc == 0 and py_set_equal
              and not chain_cycle and size_cross_ok)

    result = {
        "stage": "stage1_traversal_count",
        "reference_table": str(TSV.relative_to(ROOT)),
        "header": {"HBUCKETS_INIT": init_buckets, "HMAX": hmax,
                   "HTAB_BUCKET_CAP": cap},
        "written_keys": written,
        "put_returned_ok": put_ok,
        "htab_count_used": htab_used,
        "htab_verify_rc": verify_rc,
        "get_hits_via_upper_interface": get_hits,
        "value_matches_against_table": value_matches,
        "python_chain_traversed_nodes": py_nodes,
        "python_chain_key_set_equal": py_set_equal,
        "chain_cycle_detected": chain_cycle,
        "ctypes_sizeof_htab": ctypes_size,
        "nm_symbol_size_bytes": symbol_size,
        "size_layout_cross_check": size_cross_ok,
        "counts_equal_written": counts_equal,
        "pass": passed,
    }
    STAGE1_JSON.write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n",
                           encoding="utf-8")

    print("== Stage 1: traversal key count vs comparison table ==")
    print(f"reference table rows (written)      : {written}")
    print(f"htab_put accepted                    : {put_ok}")
    print(f"htab_count(t)->used                  : {htab_used}")
    print(f"htab_verify rc                       : {verify_rc}")
    print(f"htab_get hits via upper interface   : {get_hits}")
    print(f"values matching reference table      : {value_matches}")
    print(f"python chain-walk nodes counted      : {py_nodes} "
          f"(key set equal={py_set_equal}, cycle={chain_cycle})")
    print(f"sizeof(htab_t): ctypes={ctypes_size}B "
          f"nm-symbol={symbol_size}B cross-check={size_cross_ok}")
    print(f"STAGE1 RESULT: {'PASS' if passed else 'FAIL'} — "
          f"统计查回 {get_hits}/{written} 键，与写入键数相等")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
