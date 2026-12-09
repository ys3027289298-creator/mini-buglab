#!/usr/bin/env python3
"""汇总四段验收证据，产出 artifacts/metrics.json 与 artifacts/metrics_summary.md。
四个指标各挂各的线，任一条不过则 overall=false。
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
A = ROOT / "artifacts"
E = A / "evidence" / "after"
LIMIT_SIZE = 24 * 1024
LATENCY_STRICT_NS = 300
LATENCY_GROW8_NS = 350


def load(name: str):
    p = E / name
    return json.loads(p.read_text(encoding="utf-8")) if p.exists() else None


def main() -> int:
    s1 = load("stage1.json")
    s2 = load("stage2.json")
    s2san = load("stage2_san.json")
    lat = load("latency.json")
    size = load("size.json")
    san_log = (E / "stage2_san.log").read_text(encoding="utf-8", errors="replace") \
        if (E / "stage2_san.log").exists() else ""
    san_clean = ("runtime error:" not in san_log and
                 "AddressSanitizer" not in san_log and
                 "UndefinedBehaviorSanitizer" not in san_log and
                 "SUMMARY: " not in san_log)

    # ---- M1: 遍历统计键数 == 写入键数 ----
    m1 = {
        "name": "M1 遍历统计键数与写入键数相等",
        "value": f"{s1['get_hits_via_upper_interface'] if s1 else '?'} / "
                 f"{s1['written_keys'] if s1 else '?'} keys",
        "gate": "查回数 == 写入数 == 64，值全匹配",
        "pass": bool(s1 and s1["pass"] and
                     s1["get_hits_via_upper_interface"] == s1["written_keys"] == 64),
        "evidence": "artifacts/evidence/after/stage1.json, stage1.log, reference_kv.tsv",
    }

    # ---- M2: 检查工具下连续 8 次扩容，每轮键集合完全相同 ----
    rounds_ok = bool(s2 and s2["pass"] and
                     all(r["set_equal"] and r["verify_rc"] == 0 and r["missing"] == 0
                         for r in s2["rounds_detail"]) and
                     len(s2["rounds_detail"]) == 8)
    san_rounds_ok = bool(s2san and s2san["pass"])
    m2 = {
        "name": "M2 检查工具跑连续扩容 8 次，逐轮键集合相同且无越界",
        "value": f"plain 8 rounds set_equal={rounds_ok}; san(ASan+UBSan) pass={san_rounds_ok}, "
                 f"clean={san_clean}",
        "gate": "8 轮 digest 与基线全同；verify=0；sanitizer 无诊断",
        "pass": rounds_ok and san_rounds_ok and san_clean,
        "evidence": "artifacts/evidence/after/stage2_plain.log, stage2_san.log, "
                    "stage2.json, stage2_san.json",
    }

    # ---- M3: 单次查询分位 <= 300 ns（另挂 8 连扩后 <= 350 ns 线） ----
    phases = {p["phase"]: p for p in lat["phases"]} if lat else {}
    p99_worst = max((p["p99_ns"] for p in phases.values()), default=None)
    grow8 = phases.get("after_8_grows_2048buckets")
    grow8_p99 = grow8["p99_ns"] if grow8 else None
    m3 = {
        "name": "M3 单次查询分位延迟 <= 300 ns（p99，全部阶段取最差）",
        "value": f"worst p99={p99_worst:.0f} ns" if p99_worst is not None else "missing",
        "gate_ns": LATENCY_STRICT_NS,
        "pass": bool(p99_worst is not None and p99_worst <= LATENCY_STRICT_NS),
        "extra_line_350ns_after_grow8": {
            "p99_ns": grow8_p99,
            "gate_ns": LATENCY_GROW8_NS,
            "pass": bool(grow8_p99 is not None and grow8_p99 <= LATENCY_GROW8_NS),
            "max_ns": grow8["max_ns"] if grow8 else None,
        },
        "evidence": "artifacts/evidence/after/latency.json, latency.log",
    }

    # ---- M4: 表结构符号表尺寸 <= 24 KiB ----
    sym_size = size["default"]["symbol_size_bytes"] if size else None
    m4 = {
        "name": "M4 表结构 htab_t 符号表尺寸 <= 24 KiB",
        "value": f"{sym_size} B = {sym_size / 1024:.3f} KiB" if sym_size else "missing",
        "gate_bytes": LIMIT_SIZE,
        "pass": bool(sym_size is not None and sym_size <= LIMIT_SIZE),
        "evidence": "artifacts/evidence/after/size.json, size_symbol.txt",
    }

    metrics = {"metrics": [m1, m2, m3, m4],
               "all_pass": all(m["pass"] for m in (m1, m2, m3, m4))}
    (A / "metrics.json").write_text(json.dumps(metrics, indent=2, ensure_ascii=False) + "\n",
                                    encoding="utf-8")

    lines = ["# 验收指标汇总（四个指标各挂各的线）", "",
             "| 指标 | 实测值 | 闸门 | 结果 | 证据 |",
             "|---|---|---|---|---|"]
    for i, m in enumerate(metrics["metrics"], 1):
        gate = m.get("gate")
        if gate is None:
            gate = m.get("gate_ns") or m.get("gate_bytes") or "—"
            if isinstance(gate, int):
                gate = f"≤ {gate} ns" if "ns" in m["name"] else f"≤ {gate} B (24 KiB)"
        lines.append(f"| M{i} | {m['value']} | {gate} | "
                     f"{'✅ PASS' if m['pass'] else '❌ FAIL'} | `{m['evidence']}` |")
    e350 = m3["extra_line_350ns_after_grow8"]
    lines += ["",
              f"另一条延迟线（8 连扩后单次查询 ≤ 350 ns，分位）："
              f"p99={e350['p99_ns']:.0f} ns，max={e350['max_ns']} ns → "
              f"{'✅ PASS' if e350['pass'] else '❌ FAIL'}。"]

    # 压测证据（非四项闸门，支撑“稳定复现/长时间压测”）
    stress10 = load("stress_10min.json")
    stress_san = load("stress_san.json")
    lines += ["", "## 压测证据（连续反复 8 连扩，全量逐轮核对）", ""]
    if stress10:
        lines.append(
            f"- 原生 -O2 十分钟压测：{stress10['duration_s']:.0f}s 内 "
            f"{stress10['cycles']:,} 个循环、{stress10['grow_rounds']:,} 次扩容轮、"
            f"约 {stress10['key_checks_approx']:,} 次键核对，failures={stress10['failures']} "
            f"→ {'✅ PASS' if stress10['pass'] else '❌ FAIL'}（`stress_10min.log/.json`）")
    if stress_san:
        lines.append(
            f"- ASan+UBSan 下 60s 压测：{stress_san['cycles']:,} 个循环、"
            f"{stress_san['grow_rounds']:,} 次扩容轮、约 {stress_san['key_checks_approx']:,} 次键核对，"
            f"无任何 sanitizer 诊断，failures={stress_san['failures']} "
            f"→ {'✅ PASS' if stress_san['pass'] else '❌ FAIL'}（`stress_san.log/.json`）")

    lines += ["",
              f"**总判定：{'四条线全部 PASS' if metrics['all_pass'] else '存在未通过的线'}**",
              "",
              "复现：`bash scripts/acceptance.sh`（构建 + 两段验收 + 分位/尺寸测量）；"
              "十分钟压测：`./build/accept/grow_check --stress 600 "
              "--json artifacts/evidence/after/stress_10min.json`。",
              ""]
    (A / "metrics_summary.md").write_text("\n".join(lines), encoding="utf-8")

    for i, m in enumerate(metrics["metrics"], 1):
        print(f"M{i}: {'PASS' if m['pass'] else 'FAIL'}  {m['name']} — {m['value']}")
    print(f"350ns line after grow8: p99={e350['p99_ns']} -> "
          f"{'PASS' if e350['pass'] else 'FAIL'}")
    print(f"OVERALL: {'ALL PASS' if metrics['all_pass'] else 'HAS FAILURE'}")
    return 0 if metrics["all_pass"] else 1


if __name__ == "__main__":
    sys.exit(main())
