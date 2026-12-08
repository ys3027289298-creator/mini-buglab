#!/usr/bin/env python3
"""读取验收 JSON 账本，渲染两份分段报告 + 一份崩溃诊断报告。

用法: python3 -I report_gen.py <ledger.json> <out_dir>
四组指标各自独立记账：报告里每一项单独给 PASS/FAIL，破一项只作废一项。
"""
import json
import os
import sys


def line(title, ok):
    return f"{'PASS' if ok else 'FAIL'}  {title}"


def main():
    ledger_path, out_dir = sys.argv[1], sys.argv[2]
    with open(ledger_path, encoding="utf-8") as f:
        d = json.load(f)
    os.makedirs(out_dir, exist_ok=True)

    m1 = d["m1_deep_chain"]
    m4 = d["m4_stack_depth"]
    m2 = d["m2_time_100k"]
    m3 = d["m3_time_10k"]
    det = d["determinism"]

    # ---- 段1：深链（退出码 + 访问数差），并附栈深度与确定性 ----
    stage1 = f"""# 段1 验收报告 · 深链遍历（退出码 / 访问数）

## m1 一万层深链能否走完
- 链深度:           {m1['depth']} 层
- 树中节点总数:     {m1['total_nodes']}
- 实际访问节点数:   {m1['visited']}
- 访问数 - 节点总数: {m1['visited_minus_total']}   （要求严格为 0）
- 进程退出码:       {m1['exit_code']}            （要求为 0，不接受栈溢出信号）
- 结论:             {line('一万层深链走完且访问差为零', m1['pass'])}

## m4 递归深度（运行时读栈指针测算）
- 遍历期间真实 C 栈增量: {m4['stack_bytes_used']} 字节
- 实测本机每递归帧字节:  {d['bytes_per_native_frame']:.0f} 字节（探针在最深帧读 sp）
- 折算实际 C 调用帧数:   {m4['observed_c_frames']} 帧
- 限制:                  {m4['limit']} 层
- 结论:             {line('真实递归深度不超过 1024 层', m4['pass'])}
  （显式栈的帧在堆上，C 调用栈只有外层常数帧，与树深无关）

## 确定性：同一棵树走两遍
- 两遍访问顺序完全相同: {det['two_passes_equal']}
- 首个差异序号:         {det['first_diff_index']}（-1 表示无差异）
- 结论:             {line('两遍遍历顺序逐节点一致', det['two_passes_equal'])}
"""
    with open(os.path.join(out_dir, "stage1_deep_chain.md"), "w", encoding="utf-8") as f:
        f.write(stage1)

    # ---- 段2：计时（十万节点主项 + 一万节点独立项）----
    stage2 = f"""# 段2 验收报告 · 计时（各跑 {m2['reps']} 次取最小值与中位数）

## m2 走十万个节点（最大规模组）
- 节点数:           {m2['nodes']}（实际访问 {m2['visited']}）
- 最小耗时:         {m2['min_ms']:.4f} ms
- 中位耗时:         {m2['median_ms']:.4f} ms
- 主线:             40 ms
- 允许权衡上限:     55 ms（换显式栈，但不接受栈溢出）
- 结论:             {line('十万节点耗时 <= 40 ms', m2['pass'])}

## m3 走一万个节点（与最大规模组分开记账）
- 节点数:           {m3['nodes']}（实际访问 {m3['visited']}）
- 最小耗时:         {m3['min_ms']:.4f} ms
- 中位耗时:         {m3['median_ms']:.4f} ms
- 线:               4 ms
- 结论:             {line('一万节点耗时 <= 4 ms', m3['pass'])}

## 独立记账说明
m1/m2/m3/m4 四组各自判定，任一组破线只作废该组，不牵连其它三组。
本次账本 all_pass = {d['all_pass']}。
"""
    with open(os.path.join(out_dir, "stage2_timing.md"), "w", encoding="utf-8") as f:
        f.write(stage2)

    # ---- 汇总：四组各一行，破线独立 ----
    summary = f"""# 验收总览 · 四组指标独立记账

| 指标 | 要求 | 实测 | 结果 |
|------|------|------|------|
| m1 深链 | 1万层走完，访问差=0，退出码=0 | 访问差 {m1['visited_minus_total']}，退出码 {m1['exit_code']} | {'PASS' if m1['pass'] else 'FAIL'} |
| m2 十万节点计时 | <= 40 ms（55 ms 为显式栈权衡上限） | {m2['min_ms']:.4f} ms | {'PASS' if m2['pass'] else 'FAIL'} |
| m3 一万节点计时 | <= 4 ms | {m3['min_ms']:.4f} ms | {'PASS' if m3['pass'] else 'FAIL'} |
| m4 递归深度 | <= 1024 层（运行时读 sp 测算） | {m4['observed_c_frames']} 帧 | {'PASS' if m4['pass'] else 'FAIL'} |
| 确定性 | 同树两遍顺序完全相同 | 相同={det['two_passes_equal']} | {'PASS' if det['two_passes_equal'] else 'FAIL'} |
"""
    with open(os.path.join(out_dir, "summary.md"), "w", encoding="utf-8") as f:
        f.write(summary)

    print("wrote stage1_deep_chain.md / stage2_timing.md / summary.md to", out_dir)


if __name__ == "__main__":
    main()
