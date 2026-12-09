# bufpool 验收套件（四项验收 + 尺寸硬门槛）

被验收模块：`include/bufpool.h` + `src/bufpool.c`
固定块池：`BLK=64` 字节/块，`NBLK=8` 块；`pool_t` 符号表尺寸 **548 字节**（≤ 640）。

## 缺陷与修复

原 `pool_alloc` 在 8 块取满后，用 `i = p->n`（此时为 8）继续写 `p->used[8]`
（越出 `used[8]` 数组、恰好踩到相邻的 `p->n`），并返回 `p->mem + 8*BLK`
（池存储末尾之后的地址）。调用方再向该地址写整块时，会踩坏栈上保护字/返回地址，
表现为 `SIGABRT`（stack smashing）或 `SIGSEGV`，两次信号还可能不同。

修复：失败路径先做一次 `p->n >= NBLK` 判断，池满立即返回 `NULL`；
扫描循环失败的兜底也返回 `NULL`，任何情况下都不交出池外指针。
结构布局与 API 不变，未新增占用记录字段（尺寸不膨胀），未加锁（单线程验收路径，
避免把失败取用耗时顶上去）。

## 样本与记录（一一对应任务书）

| 记录 | 验收项 | 样本 | 判定线 |
|---|---|---|---|
| `record_1_full_null.txt` | ① 池满再取必须返回空（两档） | `func_seq.c`（与②同一段序列） | `extra == NULL` |
| `record_2_block_integrity.txt` | ② 已取走块整块比对，一字节不改 | 同上 | 512/512 字节一致 + 双跑地址序列一致 + ASan/UBSan 干净 |
| `record_3_fail_latency_quantile.txt` | ③ 失败取用分位数 | `stress_timing.c`（与④同一压测/计时器） | P99 ≤ 60 ns（权衡上限 80 ns） |
| `record_4_burst_1000_total.txt` | ④ 连续失败 1000 次总耗时 | 同上 | 中位数 ≤ 30 µs；P95 ≤ 40 µs 硬上限 |
| `record_5_pool_size.txt` | 尺寸硬门槛 | `size_probe.c`（全局 `pool_t pool_size_probe`） | `nm -S`/`readelf -s` 符号尺寸 ≤ 640 B |
| `record_6_check_modes.txt` | 附带回归 | 仓库自带 `tests/test_bufpool.c` | Makefile plain/asan/tsan 三种模式全部退出 0、零检查报告 |

功能两项共用同一段取用序列（取 8 块 → 整块确定性图案填充 → 第 9 次取用），
并在同一池上复位后跑第二遍比对绝对地址序列；脚本还另起进程比对偏移序列、
在 `setarch -R`（关 ASLR）下比对绝对地址。耗时两项共用同一个
`CLOCK_MONOTONIC` 压测：③ 是 20000 次逐次循环计时的分位数，
④ 是每轮恰好 1000 次失败的整段计时（21 轮 × 10 个进程，O0 与 O2 各跑一遍）。

## 运行

```bash
bash acceptance/run_acceptance.sh            # 完整验收，约 1–3 分钟
TIME_RUNS=3 bash acceptance/run_acceptance.sh # 缩短计时进程轮数
```

- 报告输出到 `artifacts/acceptance/record_*.txt`，每份自带 `VERDICT: PASS/FAIL`；
  汇总在 `artifacts/acceptance/SUMMARY.txt`。
- 重新编译的发布产物落到 `artifacts/storage/`：`bufpool.o`（-O2 -g）、
  `libbufpool.a`、`libbufpool.so`、优化版样本二进制与 `MANIFEST.sha256`。
- 脚本退出码：五份正式记录全部 PASS 为 0；任一失败为 1；构建失败为 2。

脚本不依赖网络，只使用 gcc/binutils（`nm`、`readelf`）、`make`、`bash`；
TSan 在 WSL2 下需要 `setarch x86_64 -R` 关闭 ASLR（脚本自动检测，没有则跳过该变通）。
