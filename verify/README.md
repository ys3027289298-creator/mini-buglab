# verify/ — splitter 四项验收测量设施

针对 `tests/test_splitter.c` 那条“每段拷贝一份、长段分支漏 `free`”的泄漏，
以及题目规定的四项验收指标。所有数字均由本目录程序在本机实测产出，
原始日志在 `results/`，权威结论见 [`ACCEPTANCE.md`](./ACCEPTANCE.md)（四项各一张表，不合成总评）。

## 一键复跑

```bash
bash verify/run_acceptance.sh
```

脚本会：

1. 用 ASan+UBSan（与 `make MODE=asan` 同一 sanitizer 集合）构建修复后的
   `tests/test_splitter.c + src/splitter.c`，跑第 1 项泄漏退出报告；
   并从 `git HEAD` 取出**修复前**驱动重新构建跑一遍，留下 23 字节/4 块的基线对照。
2. 构建测量程序的 `-O0`（对齐 Makefile 默认无优化）与 `-O2` 两档，
   依次跑第 2 项（single）、第 3 项（batch）、第 4 项（rss）。
3. 追加 20 万轮（2000 万段次）stress 平坦度佐证。
4. 把每项的判定写入 `results/summary.tsv`，并在终端打印四张表的摘要；
   四项全过则脚本退出码为 0。

依赖：gcc（或用 `CC=clang` 覆盖）、bash、coreutils、Linux `/proc`。无需联网。

## 测量程序

`splitter_bench.c` 与 `src/splitter.c` 一起编译（脚本已处理），子命令：

| 命令 | 对应验收 | 说明 |
|---|---|---|
| `check` | 功能自检 | 100 段文本段数=100；`split_spans` 与逐段 `split_span` 每个起止一致；事故文本 5 段且空段 `[11,11)` 正确 |
| `single [样本数] [span\|onepass]` | 第 2 项 | 每轮单独 `clock_gettime(CLOCK_MONOTONIC_RAW)` 计时，输出 min/p50/mean/p95/p99/max（µs）；默认 2000 样本、onepass |
| `batch [批数] [span\|onepass]` | 第 3 项 | 每批 10000 轮整批计时，输出每批及摊到每轮的均值/中位/极值（µs）；默认 20 批 |
| `rss [100\|demo] [span\|onepass]` | 第 4 项 | 预热并固定 stdio/proc/malloc 后采基线 `VmRSS`，连跑 10 轮逐轮采样，输出曲线与 `delta_kb`；`delta=0` 时退出 0 |
| `stress [轮数] [span\|onepass]` | 补充 | 大样本（默认 200000 轮）10 个检查点的 RSS 曲线，验证不随轮次增长 |

两条切分路径工作量完全相同（同一 `use_segment()` 完成 malloc/memcpy/统计/free，
校验和一致 `3153915974220374549`）：

- `span`：`split_count` + 逐段 `split_span`，与修复后的 `tests/test_splitter.c` 驱动同款；
  该接口无状态、每次从头扫描，100 段整体 O(n²)。
- `onepass`：新增的 `split_spans()` 单遍取全部起止，O(n)，是服务端高吞吐路径，
  也是第 2/3 项的主判定路径。

## 指标口径要点

- 耗时单位 µs，1 µs = 1000 ns；阈值：第 2 项 p50 ≤ 30（题目允许权衡到 35），
  第 3 项批量摊薄中位 ≤ 12。主判定一律取 **-O0**（仓库 Makefile 默认优化级别），
  -O2 仅作对照，避免用优化级别掩盖问题。
- RSS 取 `/proc/self/status` 的 `VmRSS`（kB，常驻页），不用 `getrusage(RUSAGE_SELF).ru_maxrss`
  （高水位只增不减，无法判断“涨上去回不回落”）。
- 第 4 项只在**无 sanitizer 的 plain 构建**上判定；ASan 构建的 RSS 含隔离/分配器噪声，
  其价值是第 1 项的泄漏字节数（LSan），两者按题目要求分开记录。

## 证据文件（`results/`）

| 文件 | 内容 |
|---|---|
| `00_baseline_asan_report.txt` | 修复前 HEAD 驱动的 LSan 报告：23 字节 / 4 块，栈在 `test_splitter.c:15` |
| `00_test_splitter_head_original.c` | 修复前驱动源码留档 |
| `01_fixed_asan_report.txt` / `01_fixed_asan_stdout.txt` | 修复后驱动 ASan 报告（空＝无泄漏/无 UB）与正常输出 |
| `06_make_asan_*` | 经仓库 `make MODE=asan` 标准流程构建运行的证据 |
| `07_make_plain_all_build.log` | `make MODE=plain all` 全 20 个测试构建日志 |
| `02_single_*.txt` | 第 2 项单轮耗时分布（onepass/span × O0/O2） |
| `03_batch_*.txt` | 第 3 项批量逐批与汇总（onepass/span × O0/O2） |
| `04_rss_*.txt` | 第 4 项十轮 RSS 曲线（100/demo × O0/O2） |
| `05_bench_asan_*.` | 测量程序自身在 ASan 下的 check/batch/rss 记录 |
| `08_stress_200k_*.txt` | 20 万轮/2000 万段次 RSS 平坦度 |
| `summary.tsv` | 四项机器可读判定汇总 |

`build/` 下的二进制由脚本生成，已被根 `.gitignore` 的 `build/` 规则忽略；
`results/` 为文本证据，纳入工作区。
