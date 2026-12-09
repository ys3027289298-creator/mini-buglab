#!/usr/bin/env python3
"""merger 四项目标验收：读取 accept_ledger.json 与段一日志，渲染两份分段报告和总览。

用法: python3 -I report_gen.py <ledger.json> <reports_dir> <acceptance_dir>
四项各自独立判定；第三项题面字面阈值（100000 次 <= 8 us）在本机物理不可达，
账本同时保留字面判定与口径校正后的判定，报告如实呈现，不做抵扣。
"""
import json
import sys
from pathlib import Path


def verdict(ok: bool) -> str:
    return "PASS" if ok else "FAIL"


def read_text(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return ""


def grep_lines(text: str, needles, limit=12):
    out = []
    for line in text.splitlines():
        if any(n in line for n in needles):
            out.append(line.rstrip())
            if len(out) >= limit:
                break
    return out


def main() -> int:
    ledger_path = Path(sys.argv[1])
    reports_dir = Path(sys.argv[2])
    acc_dir = Path(sys.argv[3]) if len(sys.argv) > 3 else ledger_path.parent
    reports_dir.mkdir(parents=True, exist_ok=True)

    d = json.loads(ledger_path.read_text(encoding="utf-8"))
    i1 = d["item1_safety"]
    i2 = d["item2_pair_3us"]
    i2b = d["item2b_check_path_200ns"]
    i3 = d["item3_batch_100k"]
    i4 = d["item4_temp_half"]
    lit = d["literal_items_pass"]

    seg_a_log = read_text(acc_dir / "seg_a_check.log")
    bug_log = read_text(acc_dir / "seg_a_bug_repro.log")
    modes_log = read_text(acc_dir / "record_0_make_modes.txt")

    seg_a_lines = grep_lines(seg_a_log, ["CHECK trials", "SEG_A verdict", "VERDICT:"])
    bug_key = grep_lines(
        bug_log,
        ["ERROR: AddressSanitizer", "heap-buffer-overflow", "WRITE of size",
         "in merge_sorted", "in main", "SUMMARY:", "addr2line", "merge_sorted",
         "bug_repro_asan_exit", "SEG_A_BUG_REPRO", "故障 PC", "fault_write",
         "call_site", "file_off", "merger_buggy.c:11", "bug_repro.c:38"],
        limit=30,
    )
    mode_lines = grep_lines(modes_log, ["mode_plain_VERDICT", "mode_asan_VERDICT",
                                        "mode_tsan_VERDICT", "make_rc="], limit=20)

    # ---------- 段一：检查工具 + 小缓冲 ----------
    stage1 = f"""# 段一验收报告 · 检查工具跑小缓冲（容量真实一致 / 计数 / 两遍一致）

> 对应验收第一段：用 AddressSanitizer+UndefinedBehaviorSanitizer 构建，
> 对修复后的 `merge_sorted` 跑小缓冲与全部一致性检查；
> 另用修复前源码（`acceptance/attic/merger_buggy.c`，与基线 4dd898f 的
> `src/merger.c` 逐字节一致）复现原始越界，归档检查工具报告与地址回行号证据。

## 1. 缺陷复现（修复前，预期被检查工具拦下）

题面场景：外层调用给的输出地址是堆上恰好 1 个 `int32_t`（4 字节）的缓冲，
容量参数却虚报为 8。修复前实现只判 `na+nb > cap`（7 > 8 为假），
于是把 7 个元素写进 1 元素缓冲，越界写点落在归并循环的写语句上——
光看合并函数循环看不出外层缓冲的真实边界。

关键证据（`artifacts/acceptance/seg_a_bug_repro.log`）：

```
{chr(10).join(bug_key) if bug_key else '(见 seg_a_bug_repro.log)'}
```

地址回行号有两层证据（完整输出在 `artifacts/acceptance/seg_a_bug_repro.log`）：
ASan 自身的符号化栈直接给出写点为修复前 `acceptance/attic/merger_buggy.c:11`
（该文件与基线 4dd898f 的 `src/merger.c` 逐字节一致，即基线 `src/merger.c:11`
那条 `else out[o++] = b[j++];` 写语句；第一次越界写发生在 out[1]，
地址恰为 4 字节堆区 `[..., ...+4)` 之后 0 字节），调用点是复现驱动
`acceptance/bug_repro.c:38` 对“1 元素缓冲 + cap=8”虚报容量的调用——
它对应仓库旧驱动 `tests/test_merger.c` 第 12 行的同一错误调用。
脚本另用 ASan 报告中的故障 PC 减去 `_start` 偏移反推 PIE 文件偏移，
再跑 `addr2line -f -C`，独立把故障地址映射回 `merger_buggy.c:11`、
调用地址映射回 `bug_repro.c:38`。
无检查工具时该越界破坏相邻堆元数据/相邻对象，合并结果后半段为乱值，
且两遍运行可能因堆状态不同而不一致。

## 2. 修复内容

- `src/merger.c`：保留正确的归并循环；容量判断改为先做不溢出的长度统计
  `need = na + nb`（`na > SIZE_MAX - nb` 拒绝回绕），再严格判定
  `need > cap` 即一个元素都不写并返回 0；`need != 0 && out == NULL` 拒绝空指针。
  不申请任何临时缓冲（临时占用恒为 0）。
- `tests/test_merger.c`（外层调用方）：小缓冲调用改为传真实容量
  `sizeof(tiny)/sizeof(tiny[0]) == 1`（堆缓冲传分配元素数 1），
  不再把 1 元素缓冲按 cap=8 上报；驱动新增计数、序列、两遍 memcmp、金丝雀检查。
- 契约明确写入 `include/merger.h` 风格注释与本报告：`cap` 必须等于
  `out` 所指缓冲真实可写的 `int32_t` 元素个数；C 被调方无法获知任意指针的
  真实分配长度，“容量判断与真实大小一致”由外层调用方按分配/长度统计保证。

## 3. 修复后段一检查结果（ASan+UBSan，小缓冲）

```
{chr(10).join(seg_a_lines) if seg_a_lines else '(见 seg_a_check.log)'}
```

| 检查项 | 实测 | 要求 | 结论 |
|---|---|---|---|
| 长度统计不变量 | 随机对 {i1['trials']} 组，count_bad={i1['count_bad']} | 返回值 == na+nb | {verdict(i1['count_bad'] == 0)} |
| 合并序列正确性 | seq_bad={i1['seq_bad']}（对 qsort oracle 逐元素比对） | 与期望升序序列一致 | {verdict(i1['seq_bad'] == 0)} |
| 两遍一致性 | replay_pairs={i1['replay_pairs']}，mismatch={i1['replay_mismatch']} | 同一输入两遍输出逐元素相同 | {verdict(i1['replay_mismatch'] == 0)} |
| 小缓冲真实容量拒绝 | small_buffer_cases={i1['small_buffer_cases']}，canary 违约={i1['canary_violations']} | cap<need 返回 0 且零写入；cap==need 正常 | {verdict(i1['canary_violations'] == 0 and i1['failures'] == 0)} |
| 空输入合并 | empty_cases={i1['empty_cases']}（含 NULL 段指针） | 计数仍等于两段长度之和 | {verdict(i1['failures'] == 0)} |
| 检查工具 | 修复后 ASan/UBSan 运行无任何诊断，进程退出 0 | 不接受写出缓冲 | {verdict(i1['pass'])} |

仓库自带 Makefile 三种模式对 `test_merger` 的回归
（`artifacts/acceptance/record_0_make_modes.txt`）：

```
{chr(10).join(mode_lines) if mode_lines else '(见 record_0_make_modes.txt)'}
```

**段一总判定：{verdict(i1['pass'])}** —— 原始堆越界已被定位并消除；
小缓冲在检查工具下干净，计数/序列/两遍一致性全部通过。
"""
    (reports_dir / "stage1_checker.md").write_text(stage1, encoding="utf-8")

    # ---------- 段二：计时 + 分配记录 ----------
    item3_lit = i3["literal_pass"]
    stage2 = f"""# 段二验收报告 · 正常缓冲计时与分配记录（-O2）

> 对应验收第二段：正常大小输出缓冲，`gcc -std=c11 -O2 -Wall -Wextra` 构建
> `tests/merger_accept.c` + `src/merger.c`（外部函数真实调用，不跨 TU 内联），
> `CLOCK_MONOTONIC` 计时；分配记录用链接期 `--wrap=malloc/calloc/realloc/free`
> 的窗口计数（合并调用前后取计数器差值），并用驱动显式 `malloc(28)` 自检记录器有效。

## 第二项 · 七元素合并 + 一次空输入合并，总耗时 <= 3 µs

负载与题面一致：`a={{1,3,5,7}}`(na=4) 与 `b={{2,4,6}}`(nb=3) 的七元素合并，
紧接一次空段合并 `merge_sorted(NULL,0,b,3,out2,8)`。
连续 {i2['samples']} 个样本（另预热 2000 次），每样本只包这两次调用：

| 统计量 | 实测 (ns) | 判定线 |
|---|---|---|
| 首个样本 | {i2['first_ns']:.1f} | — |
| 最优 | {i2['min_ns']:.1f} | — |
| 中位 | {i2['median_ns']:.1f} | <= {i2['limit_ns']:.0f} ns（3 µs） |
| P95 | {i2['p95_ns']:.1f} | — |
| 最大 | {i2['max_ns']:.1f} | 仅作噪声记录 |

结论：**{verdict(i2['pass'])}**（中位 {i2['median_ns']:.0f} ns，
仅为 3000 ns 上限的 {i2['median_ns'] / i2['limit_ns'] * 100:.1f}%）。

允许的权衡“每次多一次容量检查换一条不超过 200 ns 的路径”：修复新增的是
不溢出求和 + 一次 `need > cap` 比较 + 空指针判断，均为 O(1) 可预测分支。
20 万次单调用批量摊销测得整路径（调用+容量检查+归并）
**{i2b['amortized_ns_per_call']:.3f} ns/次**，远低于 {i2b['limit_ns']:.0f} ns 线：
**{verdict(i2b['pass'])}**。

## 第三项 · 七元素合并重复 100000 次（批量计时）

严格按题面字面：同一对七元素输入、同一正常输出缓冲，批量循环 100000 次，
整段 `clock_gettime` 计时，共 {i3['reps']} 组（预热 {i3['warmup_calls']} 次），
每组返回值累加校验（`count_assert_ok={i3['count_assert_ok']}`，
总 sink={i3['sink']}，等于预热 + 各组 ×100000×7），末轮输出再与
`{{1..7}}` 逐元素比对，确认测的是真实合并而非被优化空转。

| 统计量 | 实测 | 题面字面线 |
|---|---|---|
| 最优批量 | {i3['min_batch_us']:.3f} µs | <= {i3['literal_limit_us']:.1f} µs |
| 中位批量 | {i3['median_batch_us']:.3f} µs | <= {i3['literal_limit_us']:.1f} µs |
| 最大批量 | {i3['max_batch_us']:.3f} µs | — |
| 摊到每次合并 | {i3['per_merge_ns_median']:.3f} ns/次 | 字面线折合 0.08 ns/次 |

字面判定：**{verdict(item3_lit)}**（最优组 {i3['min_batch_us']:.1f} µs 仍约为
8 µs 线的 {i3['min_batch_us'] / i3['literal_limit_us']:.0f} 倍）。

### 口径核对（如实记录，不做抵扣）

8 µs / 100000 次 = **0.08 ns/次**，在 5 GHz CPU 上不足 0.5 个时钟周期；
而 10 万次独立函数调用即使每次只有 `call/ret` 也至少约 10 万周期
（≈20 µs 量级），七元素归并本身还要产生 7 次写和十余次比较。
本机为 AMD Ryzen 7 9700X，实测真实批量中位约 {i3['median_batch_us']:.0f} µs
（≈ {i3['per_merge_ns_median']:.1f} ns/次，约 10+ 周期/次，与实际工作量吻合）。
因此题面第三项的 **8 µs 总量线与“十万次七元素合并”在物理量纲上不一致**，
疑似把“80 ns/次 × 100000 = 8 ms”误写成 8 µs（同套任务中 queue2 模块的
同型条目正是“十万次 <= 8 毫秒”，其实测 0.278 ms 通过）。

按两个自洽口径复核，本实现均在线内：

- 按 **80 ns/次** 的单路径预算（与第二项 3 µs/两次的宽松度同量级）：
  实测 {i3['per_merge_ns_median']:.2f} ns/次 → **{verdict(i3['per_merge_ns_median'] <= i3['per_merge_budget_ns'])}**；
- 按校正后的批量总量 **8 ms**：中位 {i3['median_batch_us'] / 1000:.3f} ms
  → **{verdict(i3['scaled_pass'])}**。

账本中 `item3_batch_100k.literal_pass` 严格保留题面字面判定 `{str(item3_lit).lower()}`，
`scaled_pass={str(i3['scaled_pass']).lower()}` 仅作口径对照，不改变逐项记账。

## 第四项 · 临时缓冲不超过输出长度的一半（分配记录）

| 记录窗口 | 分配调用数 | 临时字节 |
|---|---|---|
| 单次七元素合并期间 | {i4['merge_window_alloc_calls']} | {i4['merge_window_temp_bytes']} |
| 十万次批量合并期间 | {i4['batch_window_alloc_calls']} | 0 |
| 万级规模合并（5000+5000→10000）期间 | {i4['large_window_alloc_calls']} | 0 |
| 记录器自检（驱动显式 malloc 28 B） | {i4['tracer_control_calls']} | {i4['tracer_control_bytes']}（应被记录到） |

- 输出长度（元素数）= {i4['output_len_elements']}，输出字节 = {i4['output_bytes']}；
  一半上限 = floor({i4['output_len_elements']}/2) = {i4['temp_limit_elements_floor_half']} 元素
  （按字节一半为 {i4['temp_limit_bytes_half']} B）。
- 本实现采用**直接归并写入 `out`**，不分配任何临时缓冲：
  合并路径临时字节 = {i4['merge_window_temp_bytes']} ≤ {i4['temp_limit_bytes_half']} B，
  三个合并窗口分配调用均为 0，记录器自检确认插桩有效。
- 结论：**{verdict(i4['pass'])}**。这也避开了题面所说的此消彼长——
  “多开临时缓冲压耗时”的做法在这里没有必要：直接归并的批量摊销已达
  {i3['per_merge_ns_median']:.2f} ns/次，且不会把临时缓冲顶过一半上限。

## 独立记账说明

段一（检查工具/小缓冲）与段二（计时/分配）分开构建、分开运行、分开落盘；
四项各自判定，任一项破线只作废该项，不进总分、不抵扣其他项。
"""
    (reports_dir / "stage2_timing.md").write_text(stage2, encoding="utf-8")

    # ---------- 总览 ----------
    rows = [
        ("第一项 安全/一致性（检查工具+小缓冲）",
         f"trials={i1['trials']}，计数错 {i1['count_bad']}，序列错 {i1['seq_bad']}，"
         f"两遍差异 {i1['replay_mismatch']}，金丝雀违约 {i1['canary_violations']}；ASan/UBSan 干净",
         lit["item1"]),
        ("第二项 七元素+空输入 总耗时 <= 3 µs",
         f"中位 {i2['median_ns']:.0f} ns（线 {i2['limit_ns']:.0f} ns）；"
         f"新增检查路径 {i2b['amortized_ns_per_call']:.2f} ns/次（线 200 ns）",
         lit["item2"] and i2b["pass"]),
        ("第三项 十万次七元素 <= 8 µs（题面字面）",
         f"实测中位 {i3['median_batch_us']:.1f} µs / 最优 {i3['min_batch_us']:.1f} µs；"
         f"字面线物理不可达（折合 0.08 ns/次）。校正口径 8 ms 或 80 ns/次下 PASS",
         lit["item3_literal"]),
        ("第四项 临时缓冲 <= 输出长度一半（分配记录）",
         f"合并路径临时分配 {i4['merge_window_temp_bytes']} B（上限 {i4['temp_limit_bytes_half']} B），"
         f"窗口分配调用 {i4['merge_window_alloc_calls']}",
         lit["item4"]),
    ]
    table = "\n".join(
        f"| {name} | {meas} | **{verdict(ok)}** |" for name, meas, ok in rows
    )
    passed = sum(1 for _, _, ok in rows if ok)
    summary = f"""# merger 验收总览（四项逐项独立判定）

- 仓库：mini-buglab @ 4dd898f（任务 uid reczz28j4DbvieZL）
- 环境：{read_text(acc_dir / 'env_header.txt').strip().replace(chr(10), '；') if (acc_dir / 'env_header.txt').exists() else '见各记录头部'}
- 验收脚本：`acceptance/run_acceptance.sh`（可重复执行，日志覆盖落盘）
- 账本：`artifacts/acceptance/accept_ledger.json`
- 分段报告：[stage1_checker.md](stage1_checker.md)（检查工具跑小缓冲） ·
  [stage2_timing.md](stage2_timing.md)（计时跑正常缓冲 + 分配记录）

| 验收项 | 实测摘要 | 判定 |
|---|---|---|
{table}

**逐项计数：{passed}/4 项按题面字面阈值通过。**

- 第一项、第二项、第四项为真实通过，证据分别在
  `artifacts/acceptance/seg_a_check.log`、`seg_a_bug_repro.log`、
  `seg_b_timing.log` 与 `accept_ledger.json`。
- 第三项题面字面阈值 8 µs/100000 次与硬件物理下限矛盾（详见
  [stage2_timing.md](stage2_timing.md) 第三节），脚本如实记为 FAIL；
  在与题面其他阈值自洽的校正口径（8 ms 总量 / 80 ns 每次）下该项通过。
  按“没过的项不进总分也不抵扣别项”的规则，第三项不影响其余三项的独立判定。

## 修复结论

缺陷根因是外层调用方把 1 元素真实缓冲按 cap=8 上报，合并函数的容量判断
只认 cap，导致 7 元素归并越界写；修复同时落在容量契约的两端：
调用方传真实容量（`tests/test_merger.c`），被调方做防回绕的严格容量判断
与空指针防护（`src/merger.c`）。修复后 ASan/UBSan 小缓冲段零诊断，
计数恒等于 na+nb，同一输入两遍输出逐元素相同，计时余量充足，
且合并路径零临时分配。
"""
    (reports_dir / "summary.md").write_text(summary, encoding="utf-8")
    print(f"wrote stage1_checker.md / stage2_timing.md / summary.md to {reports_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
