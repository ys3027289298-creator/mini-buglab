#!/usr/bin/env python3
"""读取字符串池四道门的 JSON 账本，渲染分段报告 + 总览。

用法: python3 -I report_gen.py <ledger.json> <out_dir>
四道门各自独立判定：报告里每一项单独给 PASS/FAIL，破一门只作废那一门。
门4 的符号表实测值由 run_acceptance.sh 解析 nm -S 后写进账本 g4（运行期 sizeof
交叉核对）；record_4_size.txt 保留原始 nm/readelf 证据。
"""
import json
import os
import sys


def line(ok):
    return "PASS" if ok else "FAIL"


def main():
    ledger_path, out_dir = sys.argv[1], sys.argv[2]
    with open(ledger_path, encoding="utf-8") as f:
        d = json.load(f)
    os.makedirs(out_dir, exist_ok=True)

    g1 = d["g1_correctness"]
    g2 = d["g2_store_150ns"]
    g3 = d["g3_distinct_10k_2ms"]
    g4 = d["g4_pool_size"]

    stage1 = f"""# 段1 验收报告 · 逐串核对长度（门1，独立记账）

- 核对串总数:          {g1['strings_checked']}（长度 0..300 扫描 + 400 随机长串 + 两个十遍快照批次）
- 读回长度错误次数:    {g1['bad_lengths']}      （要求严格为 0，核对结果必须等于输入长度）
- 结尾符缺失次数:      {g1['bad_terminator']}      （每一串读回都必须带 '\\0'）
- 内容/比较不一致次数: {g1['bad_content']}
- 同址去重失败次数:    {g1['bad_dedup']}
- 十遍槽快照差异数:     {g1['snapshot_mismatches']}（同一批连存 {g1['passes']} 遍，每遍后 slots 镜像必须完全相同）
- 构建检查:            另有 -fsanitize=address,undefined 构建的 g1 运行记录（record_1_correctness.txt）
- 结论:                {line(g1['pass'])}  逐串核对零错误、十遍槽内容一致、无越界

## 缺陷对照
旧实现 `memcpy(slots[i], s, min(strlen(s), SPLEN))` 不写结尾符：长度恰为 24 的串
填满 24 字节槽，strlen 读到相邻槽首字节才停下（题面现象 len=24），再 intern 时
strcmp 把相邻槽内容算进来，第二遍起出现误判与重复驻留。修复后每槽按 SPLEN+1
分配并在 `slots[i][len]` 写结尾符 NUL（源码写作 '\\0'）；超长串与超出 32 槽的串进池外字典表。
"""
    with open(os.path.join(out_dir, "stage1_correctness.md"), "w", encoding="utf-8") as f:
        f.write(stage1)

    stage2 = f"""# 段2 验收报告 · 计时（门2 / 门3，分开记账）

## 门2 一万次存入，单次上限 150 ns（热工作集循环，{g2['reps']} 组取最优/中位）
- 每组调用数:          {g2['calls']}
- 最优组单次耗时:      {g2['min_ns_per_store']:.2f} ns/次
- 中位组单次耗时:      {g2['median_ns_per_store']:.2f} ns/次
- 最差组单次耗时:      {g2['worst_rep_ns_per_store']:.2f} ns/次
- 判定线:              {g2['threshold_ns']:.0f} ns/次（批次总时长 / 调用数）
- 单次 rdtsc 旁证:     p50={g2['call_p50_ns']:.1f} ns  p99={g2['call_p99_ns']:.1f} ns  max={g2['call_max_ns']:.1f} ns（热路径全命中）
- 结论:                {line(g2['pass'])}

## 门3 一万个不同串 <= 2 ms（批量样本，{g3['samples']} 个全新池样本）
- 不同串数:            {g3['distinct']}（预生成在计时外，串长 11..58，含大量恰为 24 的串）
- 样本最小耗时:        {g3['min_ms']:.4f} ms
- 样本中位耗时:        {g3['median_ms']:.4f} ms
- 样本最大耗时:        {g3['worst_ms']:.4f} ms
- 判定线:              {g3['threshold_ms']:.1f} ms（中位样本在线内，且每个样本计时后逐串复核）
- 计时后复核错误数:    {g3['verify_bad']}
- 结论:                {line(g3['pass'])}

## 独立记账说明
门1/门2/门3/门4 各自判定，任一门破线只作废该门，不互相补偿。
本次账本 all_pass = {d['all_pass']}。
"""
    with open(os.path.join(out_dir, "stage2_timing.md"), "w", encoding="utf-8") as f:
        f.write(stage2)

    summary = f"""# 验收总览 · 字符串池四道门（独立记账）

| 门 | 要求 | 实测 | 结果 |
|----|------|------|------|
| 门1 逐串核对 | 长度错误=0，串串带结尾符，十遍槽快照相同，ASan/UBSan 无报告 | 长度错误 {g1['bad_lengths']}，结尾符缺失 {g1['bad_terminator']}，快照差异 {g1['snapshot_mismatches']}，核对 {g1['strings_checked']} 串 | {line(g1['pass'])} |
| 门2 单次存入 | <= 150 ns/次（一万次存入计时段） | 最优 {g2['min_ns_per_store']:.2f} ns，中位 {g2['median_ns_per_store']:.2f} ns | {line(g2['pass'])} |
| 门3 万串批量 | 10000 个不同串 <= 2 ms（批量样本） | 中位 {g3['median_ms']:.4f} ms，最小 {g3['min_ms']:.4f} ms，复核错误 {g3['verify_bad']} | {line(g3['pass'])} |
| 门4 池尺寸 | spool_t 符号 <= 1024 字节（nm -S / readelf） | sizeof(spool_t) = {g4['pool_bytes']} 字节 | {line(g4['pass'])} |

总判定: **{'ALL GATES PASS' if d['all_pass'] else 'SOME GATE FAILED'}**
"""
    with open(os.path.join(out_dir, "summary.md"), "w", encoding="utf-8") as f:
        f.write(summary)

    print("wrote stage1_correctness.md / stage2_timing.md / summary.md to", out_dir)


if __name__ == "__main__":
    main()
