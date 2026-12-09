#!/usr/bin/env python3
"""第四项指标：用符号表量 htab_t 表结构尺寸，闸门 24 KiB = 24576 字节。

做法：scripts/size_probe.c 定义全局符号 `htab_t g_htab_symbol;`，
编译后用 `nm -S` 与 `readelf -sW` 读该符号的 st_size（即 sizeof(htab_t)）。
默认容量 HTAB_BUCKET_CAP=2048（8 次翻倍所需）；另扫一组桶上限，
给出“桶数加大 -> 结构尺寸顶过 24KiB”的权衡曲线。
输出 artifacts/evidence/after/size.json 与 size_symbol.txt。
"""
from __future__ import annotations

import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EVID = ROOT / "artifacts" / "evidence" / "after"
BUILD = ROOT / "build" / "accept"
PROBE = ROOT / "scripts" / "size_probe.c"
LIMIT = 24 * 1024
SWEEP_CAPS = [256, 512, 1024, 2048, 4096]


def run(cmd: list[str]) -> str:
    p = subprocess.run(cmd, check=True, capture_output=True, text=True)
    return p.stdout + p.stderr


def measure_cap(cap: int | None, raw_lines: list[str]) -> dict:
    tag = f"cap{cap}" if cap is not None else "default"
    binpath = BUILD / f"size_probe_{tag}"
    cmd = ["gcc", "-std=c11", "-O2", "-Wall", "-Wextra",
           f"-I{ROOT / 'include'}"]
    if cap is not None:
        cmd.append(f"-DHTAB_BUCKET_CAP={cap}")
    cmd += [str(PROBE), "-o", str(binpath)]
    run(cmd)

    out = subprocess.run([str(binpath)], check=True, capture_output=True, text=True).stdout
    sizeof_m = re.search(r"sizeof\(htab_t\)=(\d+) bytes = ([\d.]+) KiB", out)
    sizeof_bytes = int(sizeof_m.group(1))
    ki_b = float(sizeof_m.group(2))
    cap_m = re.search(r"HTAB_BUCKET_CAP=(\d+)", out)
    actual_cap = int(cap_m.group(1))

    nm = subprocess.run(["nm", "-S", str(binpath)], check=True,
                        capture_output=True, text=True).stdout
    readelf = subprocess.run(["readelf", "-sW", str(binpath)], check=True,
                             capture_output=True, text=True).stdout
    nm_line = next((ln for ln in nm.splitlines() if "g_htab_symbol" in ln), "")
    re_line = next((ln for ln in readelf.splitlines() if "g_htab_symbol" in ln), "")
    # nm -S:  <addr(hex)> <size(hex)> <type> <name>
    nm_m = re.match(r"\s*[0-9a-fA-F]+\s+([0-9a-fA-F]+)\s+[A-Za-z]+\s+g_htab_symbol\s*$",
                    nm_line)
    nm_size = int(nm_m.group(1), 16) if nm_m else None
    # readelf -sW: Num: Value(hex) Size(decimal) Type Bind Vis Ndx Name
    re_size = None
    if re_line.rstrip().endswith("g_htab_symbol"):
        cols = re_line.split()
        if len(cols) >= 8:
            try:
                re_size = int(cols[2], 10)  # readelf 的 Size 是十进制
            except ValueError:
                re_size = int(cols[2], 16)

    raw_lines.append(f"$ {binpath.name}\n{out.strip()}\n$ nm -S\n{nm_line}\n"
                     f"$ readelf -sW | grep g_htab_symbol\n{re_line}\n")

    # 闸门以符号表(nm -S)量出的 st_size 为准，readelf 交叉验证
    symbol_size = nm_size if nm_size is not None else sizeof_bytes
    return {
        "compiled_cap": actual_cap,
        "sizeof_bytes": sizeof_bytes,
        "nm_S_line": nm_line.strip(),
        "nm_symbol_size_bytes": nm_size,
        "readelf_size_bytes": re_size,
        "symbol_size_bytes": symbol_size,
        "size_too": re_size == symbol_size if re_size is not None else None,
        "kib": round(symbol_size / 1024, 4),
        "limit_bytes": LIMIT,
        "pass_24kib": symbol_size <= LIMIT,
    }


def main() -> int:
    EVID.mkdir(parents=True, exist_ok=True)
    BUILD.mkdir(parents=True, exist_ok=True)
    raw: list[str] = []

    default = measure_cap(None, raw)
    sweep = []
    for cap in SWEEP_CAPS:
        sweep.append(measure_cap(cap, raw))

    result = {
        "metric": "table_structure_size_via_symbol_table",
        "symbol": "g_htab_symbol",
        "limit_bytes": LIMIT,
        "limit_kib": 24,
        "default": default,
        "cap_sweep": sweep,
        "pass": default["pass_24kib"],
    }
    (EVID / "size.json").write_text(
        json.dumps(result, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    (EVID / "size_symbol.txt").write_text(
        "# 符号表尺寸测量（nm -S / readelf -sW，符号 g_htab_symbol = htab_t 实例）\n\n"
        + "\n".join(raw) +
        "\n容量-尺寸权衡曲线：\n"
        + "".join(f"  cap={s['compiled_cap']:>5}: {s['symbol_size_bytes']:>6} B "
                  f"({s['kib']:>7.3f} KiB) <=24576 ? {'PASS' if s['pass_24kib'] else 'FAIL'}\n"
                  for s in sweep)
        + f"  default(cap={default['compiled_cap']}): {default['symbol_size_bytes']} B "
          f"({default['kib']} KiB) -> METRIC4 {'PASS' if result['pass'] else 'FAIL'}\n",
        encoding="utf-8")

    print("== Metric 4: htab_t size from symbol table (limit 24 KiB) ==")
    print(default["nm_S_line"])
    print(f"readelf st_size = {default['readelf_size_bytes']} bytes; "
          f"sizeof = {default['sizeof_bytes']} bytes ({default['kib']} KiB)")
    for s in sweep:
        print(f"  cap={s['compiled_cap']:>5}: {s['symbol_size_bytes']:>6} B "
              f"({s['kib']:>7.3f} KiB) {'PASS' if s['pass_24kib'] else 'FAIL'}")
    print(f"METRIC4 RESULT: {'PASS' if result['pass'] else 'FAIL'} — "
          f"{default['symbol_size_bytes']} B <= {LIMIT} B")
    return 0 if result["pass"] else 1


if __name__ == "__main__":
    sys.exit(main())
