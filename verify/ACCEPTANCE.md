# splitter 逗号切分：泄漏修复与四项验收报告

- 任务对象：`mini-buglab` 的 splitter 模块（`src/splitter.c` / `include/splitter.h` / `tests/test_splitter.c`）
- 事故现象：按逗号切文本、每段 `malloc` 拷一份使用；内存检查工具退出时报 **4 段共 23 字节未释放**（`alpha`/`beta`/`gamma`/`delta` 四个长段）；两小时压测常驻涨 12 MB。
- 测量环境：WSL2 Linux 6.18（x86_64），gcc 13.3.0，16 核；机上有其他并行任务，耗时以中位数/批量摊薄为准。
- 复跑入口：`bash verify/run_acceptance.sh`（自动构建、跑四项、刷新 `verify/results/summary.tsv` 与全部原始日志，退出码 0 表示四项全过）。
- **编排约定：四项各出一张表、各自判定；本报告不做合成总评。**

---

## 0. 缺陷根因与修复内容

原始驱动 `tests/test_splitter.c` 的循环里，每段都 `malloc(len+1)` 拷贝，但释放被一个长度分支挡掉：

```c
char *seg = malloc(len + 1);
...
printf(...);
/* 这里忘了释放 seg */
if (len > 3) continue;   /* 长段直接 continue，跳过下面的 free */
free(seg);
```

对文本 `"alpha,beta,,gamma,delta"`（5 段）：

| 段 | len | malloc 字节 | 原驱动去向 |
|---|---:|---:|---|
| `alpha` | 5 | 6 | `len>3` → `continue`，**泄漏** |
| `beta` | 4 | 5 | `len>3` → `continue`，**泄漏** |
| ``（空段） | 0 | 1 | 走 `free`，已释放 |
| `gamma` | 5 | 6 | `len>3` → `continue`，**泄漏** |
| `delta` | 5 | 6 | `len>3` → `continue`，**泄漏** |
| 合计 | — | — | **4 块 / 23 字节**，与检查工具退出报告逐字一致 |

ASan/LSan 基线报告（`verify/results/00_baseline_asan_report.txt`，由脚本从 git HEAD 原驱动重新构建复现）：

```
ERROR: LeakSanitizer: detected memory leaks
Direct leak of 23 byte(s) in 4 object(s) allocated from:
    #0 ... in malloc
    #1 ... in main tests/test_splitter.c:15
SUMMARY: AddressSanitizer: 23 byte(s) leaked in 4 allocation(s).
进程退出码 = 1
```

分配栈只指向 `malloc`（驱动第 15 行），只读循环本身看不出是哪一条分支漏了释放——漏释放的正是 `len > 3` 这条 `continue` 分支。

**修复（三处改动，`git diff --stat`：3 文件 +35/-3）：**

1. `tests/test_splitter.c`：删除按长度跳过释放的分支，改为**单一清理出口**——`seg` 拷贝、输出/统计使用后无条件 `free(seg)`；`malloc` 失败显式返回 1。每个分支、每一段都释放，且没有为释放额外增加判断分支。
2. `include/splitter.h` / `src/splitter.c`：新增 `split_spans()`，**单遍扫描**一次性返回全部段的 `[from,to)`（O(n)），语义与既有 `split_count`/`split_span` 完全一致（含连续逗号产生的空段），并经 `verify/splitter_bench.c check` 逐段比对两种接口的起止完全相同。
   - 既有 `split_span(i)` 每次都从头扫描，逐段调用整体 O(n²)；在 100 段、1845 字节的批量样本上它是耗时主项（见第 2/3 项对照）。`split_spans` 是服务端“一次读入、逐段拷到输出缓冲、报表按段统计”路径的正确实现，也是耗时预算的保障；旧接口保持不变、行为不变。
3. 新增验收测量/复跑设施：`verify/splitter_bench.c`（single/batch/rss/stress/check 五种模式）、`verify/run_acceptance.sh`、`verify/results/`（原始日志与 `summary.tsv`）。

> 验收分两段按题目要求分开记录：**A 段＝检查工具退出报告（第 1 项）**；**B 段＝同文本十遍常驻内存曲线（第 4 项）**。耗时两条线为第 2、3 项，各自从独立测量取数。

测量 workload 与服务端路径同构：固定确定性文本 100 段、共 1845 字节（段长 6–27 不等），每轮执行 `切分 → 每段 malloc(len+1) → memcpy 拷贝 → 长度/内容校验和统计 → free`。两条切分路径产出的校验和均为 `3153915974220374549`，证明工作量与结果一致。

---

## 表 1 ｜ 第 1 项：内存检查工具退出报告的泄漏字节数必须为 0

- 检查工具：gcc 13.3 `-fsanitize=address,undefined`（含 LeakSanitizer），与仓库 `make MODE=asan` 同一 sanitizer 集合；退出时由 LSan 报出泄漏字节/块数与分配栈。
- 判定口径：退出 `SUMMARY` 中泄漏字节数 = 0、泄漏块数 = 0、进程退出码 = 0、无任何 `ERROR:` 诊断。

| 阶段 | 驱动 | 退出报告（LSan SUMMARY） | 泄漏字节 | 泄漏块 | 退出码 | 判定 |
|---|---|---|---:|---:|---:|---|
| 修复前（git HEAD 原驱动，对照） | `tests/test_splitter.c` 原版 | `23 byte(s) leaked in 4 allocation(s)`，栈指向 `test_splitter.c:15` malloc | **23** | **4** | 1 | ❌ 不通过（复现事故） |
| 修复后（直接 ASan 构建） | 修复后驱动 | stderr 0 字节，无 `ERROR`/`SUMMARY` | **0** | **0** | **0** | ✅ 通过 |
| 修复后（仓库标准流程 `make MODE=asan build/asan/test_splitter`） | 修复后驱动 + 全部 20 个模块对象链接 | `verify/results/06_make_asan_report.txt` 为空；stdout 五段输出正常、`done` | **0** | **0** | **0** | ✅ 通过 |
| 修复后测量程序自身（`bench_asan`，check / 1 万轮 batch / 2 万轮 stress） | `verify/splitter_bench.c` | 均无 LSan/ASan 诊断（`05_bench_asan_check.txt`、`05_bench_asan_batch.txt`、`08_stress_20k_asan_rss_allocator_noise.txt`） | **0** | **0** | 0（check/batch） | ✅ 通过 |

**第 1 项结论：通过。** 检查工具退出时报出的泄漏数为零；修复前的 23 字节/4 块被同一检查精确捕获，证明检查口径有效。原始证据：`verify/results/00_baseline_asan_report.txt`、`01_fixed_asan_report.txt`（空）、`01_fixed_asan_stdout.txt`、`06_make_asan_report.txt`（空）、`summary.tsv` 第 1 行。

---

## 表 2 ｜ 第 2 项：切 100 段单轮耗时上限 30 µs（允许权衡到 35 µs）

- 测量方式：`splitter_bench single 2000 onepass`；300 轮预热后，对 2000 个“切 100 段＋逐段拷贝＋统计＋释放”的完整单轮分别用 `CLOCK_MONOTONIC_RAW` 计时，取分布。
- 主判定采用 **-O0**（与仓库 Makefile 默认 `CFLAGS=-std=c11 -Wall -Wextra -Iinclude -g`、无优化一致，最保守）；另列 -O2 对照。
- 阈值：中位数 ≤ 30 µs 为通过；30–35 µs 为题目允许的“换每段都释放”权衡区间；> 35 µs 不通过。

| 构建/路径 | 样本数 | min (µs) | **p50 中位 (µs)** | p95 (µs) | p99 (µs) | 阈值 | 判定 |
|---|---:|---:|---:|---:|---:|---|---|
| `-O0`（Makefile 默认级别）＋`split_spans` 单遍 | 2000 | 3.24 | **3.33** | 3.36 | 4.27 | ≤30（权衡≤35） | ✅ 通过（约 9 倍余量） |
| `-O2`＋`split_spans` 单遍 | 2000 | 1.71 | **1.74** | 1.83 | 2.79 | ≤30 | ✅ 通过 |
| 对照：`-O2`＋旧 API 逐段 `split_span`（驱动同款 O(n²) 循环） | 1000 | 27.67 | 28.98 | 36.12 | 54.05 | ≤30 | ⚠️ 中位贴线（均值 30.34、p95 已超 35） |
| 对照：`-O0`＋旧 API 逐段 `split_span` | 1000 | 48.35 | 49.37 | 60.80 | 75.00 | ≤30/35 | ❌ 不通过（O(n²) 重扫所致，非释放分支） |

注：个别样本 max 达数十 µs（共享机调度抖动），不影响中位数判定；原始分布见 `02_single_onepass_O0.txt`、`02_single_onepass_O2.txt`、`02_single_span_O2.txt`、`02_single_span_O0.txt`。

**第 2 项结论：通过。** 修复后的生产单遍路径在仓库默认无优化构建下中位 3.33 µs，远低于 30 µs 上限，也无需动用 35 µs 权衡。泄漏修复采用无条件单次 `free`，没有给每个分支增加判断；真正的耗时瓶颈是旧逐段接口的重复扫描，已由新增 O(n) `split_spans` 消除。

---

## 表 3 ｜ 第 3 项：切 100 段重复 1 万次的批量样本 ≤ 12 µs（从批量样本量）

- 测量方式：`splitter_bench batch 20 onepass`；共 20 个批次，每批连续执行 **10000 轮**（每轮切 100 段并完成拷贝/统计/释放），整批一次计时；每轮摊薄 = 批总耗时 / 10000；再对 20 个批次取分布。
- 阈值：摊到每轮的批量中位耗时 ≤ 12 µs。

| 构建/路径 | 批次数 | 每轮摊薄 均值 (µs) | **每轮摊薄 中位 (µs)** | 最佳批次 (µs) | 最差批次 (µs) | 单批 1 万轮耗时 | 阈值 | 判定 |
|---|---:|---:|---:|---:|---:|---:|---|---|
| `-O0`＋`split_spans` 单遍（主判定） | 20 | 3.37 | **3.34** | 3.30 | 4.02 | ≈ 33.7 ms | ≤12 | ✅ 通过（最差批次仍仅 4.02） |
| `-O2`＋`split_spans` 单遍 | 20 | 1.91 | **1.86** | 1.80 | 2.15 | ≈ 19.1 ms | ≤12 | ✅ 通过 |
| 对照：`-O2`＋旧 API 逐段 `split_span` | 10 | 31.21 | 31.23 | 30.28 | 33.53 | ≈ 312 ms | ≤12 | ❌ 不通过（O(n²)） |
| 对照：`-O0`＋旧 API 逐段 `split_span` | 10 | 51.16 | 51.38 | 50.08 | 52.04 | ≈ 512 ms | ≤12 | ❌ 不通过（O(n²)） |

说明：第 2 项是单轮独立计时（含每次时钟调用），第 3 项是紧凑批量整段计时后摊薄，后者反映暖缓存/流水线稳态，数值更低且波动更小；两项口径不同，分别按各自阈值判定。

**第 3 项结论：通过。** 批量样本摊到每轮中位 3.34 µs（-O0）/ 1.86 µs（-O2），20 个批次无一超过 4.02 µs，距 12 µs 上限有 3 倍以上余量。原始日志：`03_batch_onepass_O0.txt`、`03_batch_onepass_O2.txt`（含逐批数值）、`03_batch_span_*.txt`。

---

## 表 4 ｜ 第 4 项：同一段文本切十遍后常驻内存回到起点（前后两次采样差 = 0）

- 测量方式（B 段验收，与第 1 项的检查工具报告分开记录）：`splitter_bench rss 100 onepass`，**plain 构建（无 sanitizer）**。先打印表头/刷新 stdio、预热 3 轮、预读 `/proc/self/status`、预热计时器，使一次性初始化全部落在基线之前；随后采基线 `VmRSS`（kB，读 `/proc/self/status`，不用只增不减的 `ru_maxrss`），连跑 10 轮，每轮结束采一次 RSS。
- 判定口径：第 10 轮后 RSS − 基线 = **0 kB**，且 10 轮中每一轮都回到基线同一水平；进程退出码 0。
- 为什么不用 ASan 测 RSS：ASan 的隔离/ quarantine 与影子内存分配器会让 RSS 随分配规模明显抬高（见 `05_bench_asan_rss_under_sanitizer_not_criterion.txt`，仅作记录），泄漏的**字节数**由第 1 项 LSan 精确判定；RSS 曲线只在 plain 构建下作为“反复切分不累积”的行为证据。

| 配置 | 基线 VmRSS (kB) | 第 1–10 轮每轮 VmRSS (kB) | 终值 (kB) | **前后差 Δ (kB)** | 回到基线的轮数 | 退出码 | 判定 |
|---|---:|---|---:|---:|---:|---:|---|
| `-O2`，100 段文本（1845 B），单遍 | 1744 | 1744（十轮全部相同，每轮 Δ=0） | 1744 | **0** | **10/10** | 0 | ✅ 通过 |
| `-O0`，100 段文本，单遍 | 1744 | 1744（十轮全部相同） | 1744 | **0** | 10/10 | 0 | ✅ 通过 |
| `-O2`，原始事故文本 `"alpha,beta,,gamma,delta"`（5 段） | 1740 | 1740（十轮全部相同） | 1740 | **0** | 10/10 | 0 | ✅ 通过 |
| `-O0`，原始事故文本（5 段） | 1748 | 1748（十轮全部相同） | 1748 | **0** | 10/10 | 0 | ✅ 通过 |

补充长样本压测（`splitter_bench stress 200000 onepass`，即 **20 万轮 × 100 段 = 2000 万次段拷贝/释放**，10 个检查点）：

| 构建 | 基线 (kB) | 10 个检查点 RSS (kB) | Δ (kB) | 结论 |
|---|---:|---|---:|---|
| `-O2` | 1804 | 1804 / 1804 / … / 1804（全部相同） | **0** | ✅ `PASS_FLAT`，约 1.84 µs/轮 |
| `-O0` | 1812 | 1812（全部相同） | **0** | ✅ `PASS_FLAT`，约 3.36 µs/轮 |

这是对“两小时压测常驻涨 12 MB”的压缩佐证：修复后在 2000 万次拷贝/释放尺度上 RSS 无任何上升趋势（若有泄漏，检查点会逐档增长而非持平）。原始日志：`04_rss_100_onepass_O2.txt`、`04_rss_100_onepass_O0.txt`、`04_rss_demo_onepass_O2.txt`、`04_rss_demo_onepass_O0.txt`、`08_stress_200k_O2.txt`、`08_stress_200k_O0.txt`。

**第 4 项结论：通过。** 十遍曲线每一遍结束后常驻内存都回到同一水平，前后两次采样之差为 0 kB；放大到 2000 万段次仍然平坦。

---

## 验收记录分开存档（对应题目“两段分开记”）

| 验收段 | 看什么 | 本报告对应表 | 原始证据 |
|---|---|---|---|
| A 段：检查工具退出报告 | LSan 退出报出的泄漏字节/块与分配栈 | 表 1 | `verify/results/00_baseline_asan_report.txt`（修复前 23/4）、`01_fixed_asan_report.txt`（空）、`06_make_asan_report.txt`（仓库 Makefile ASan 流程，空） |
| B 段：十遍常驻内存曲线 | 每轮后 VmRSS 与前后采样差 | 表 4 | `verify/results/04_rss_*.txt`、补充 `08_stress_200k_*.txt` |
| 耗时线 1：单轮 100 段 | p50 对 30/35 µs | 表 2 | `verify/results/02_single_*.txt` |
| 耗时线 2：批量 1 万次 | 批量摊薄中位对 12 µs | 表 3 | `verify/results/03_batch_*.txt` |

机器可读汇总：`verify/results/summary.tsv`（每项一行：项目 / 判定 / 口径 / 阈值 / 实测）。复跑：`bash verify/run_acceptance.sh`（脚本退出码 0 = 四项全部 PASS；脚本只汇总四项，不生成合成总评）。

## 构建完整性

- `make MODE=asan build/asan/test_splitter`：通过，`-Wall -Wextra` 无 splitter 相关警告；运行退出 0、无 sanitizer 报告。
- `make MODE=plain all`：20 个测试二进制全部构建成功（`verify/results/07_make_plain_all_build.log`；仅有的两条 `-Wuse-after-free` 警告来自**另一个既有缺陷模块** `tests/test_tracker.c`，与本次 splitter 改动无关）。
- 改动仅触及 splitter 模块与新增 `verify/` 设施；未改动 Makefile 与其他模块。
