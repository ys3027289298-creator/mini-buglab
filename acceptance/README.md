# queue2 SPSC 队列 —— 修复与四口径验收套件

目标模块：`include/queue2.h` + `src/queue2.c`（单生产者单消费者无锁环形队列，`QCAP=8`）。
验收口径来自任务书，四项**各自独立测量、互不平均**；另分两段出报告
（单线程功能段、ThreadSanitizer 双线程并发段）。

## 一键复跑

```bash
bash acceptance/run_all.sh
```

- 产物全部写入 `artifacts/reports/`（原始日志、JSON 对账、`gate_results.tsv`）
  与 `artifacts/runs/`（每轮的两侧日志、SQLite 库、末尾快照）。
- 退出码 0 表示所有闸门通过；`gate_results.tsv` 是四项口径的机器可读判定。
- 依赖：`gcc`（本机 13.3）、`python3`（标准库 `sqlite3`）、`nm`/`readelf`、
  `setarch`、`timeout`；`clang`（18）可选，用于 TSan 交叉复核。
- 本机内核 `6.18.x-microsoft-standard-WSL2` 下，gcc/clang 的 ThreadSanitizer
  直接运行会报 `FATAL: ThreadSanitizer: unexpected memory mapping`
  （新内核 ASLR 布局与 TSan 不兼容）。脚本统一用
  `setarch x86_64 -R`（关闭 ASLR）运行 TSan，不改变竞争检测语义；
  最小冒烟程序验证过该方式能稳定检出数据竞争。

## 修复要点

原实现的 `head`/`tail`/`data[]` 全是普通访问，`lq_push` 中
“写槽位 → 写 head”、`lq_pop` 中“读 head → 读槽位 → 写 tail”之间
没有任何原子/序保证，构成 C11 数据竞争（未定义行为）。x86-64 TSO 下
多数时序侥幸正确，但在交错调度/编译器优化/弱序架构上会丢元素。

修复采用标准 SPSC 发布协议（C11 `<stdatomic.h>`）：

| 操作 | 顺序 | 作用 |
|------|------|------|
| push 读自己的 `head` | relaxed | 单写者索引，无需同步 |
| push 读 `tail` | acquire | 看到消费者已释放的槽位 |
| push 写 `data[h%8]` | relaxed | 顺序由 head 发布担保 |
| push 发布 `head=h+1` | release | 与 pop 的 acquire 构成 HB，数据可见 |
| pop 读自己的 `tail` | relaxed | 单写者索引 |
| pop 读 `head` | acquire | 非空时槽位数据已完整 |
| pop 读 `data[t%8]` | relaxed | 由 head 的 release/acquire 排序 |
| pop 发布 `tail=t+1` | release | 与 push 的 acquire 构成 HB，槽位可复用 |

结构体字段改为 `_Atomic`，布局不变：`int data[8]`(32B) + 两个
`unsigned`(各 4B) = **`sizeof(lq_t)=40`**。`-O2` 生成的热路径汇编
（见 `acceptance/diag/queue2_fixed.s`）全部是普通 `movl`，
**没有 `lock`/`mfence`/`xchg`**——x86-64 上 acquire/release 由 TSO
天然提供，修复不引入额外原子指令，因此没有任务书所述“加一次原子操作
顶掉三成吞吐”的代价（纯队列实测约 3100 万元素/秒）。

## 四个口径怎么量

| 项 | 驱动/脚本 | 测量方式 | 通过线 |
|----|-----------|----------|--------|
| M1 计数差 | `stress360.c` ×2 + `verify_counts.py` | 每轮 360000 次双线程；驱动结束打印 `diff`；Python 以 `-I` 独立统计 `producer.log` 的 `P` 行数、`consumer.log` 的 `C` 行数、两侧 `*.snapshot` 计数、SQLite `consumer.db` 的 `records` 行数与序号连续性 | 两遍 `diff=0`，四源均为 360000 |
| M2 一秒快照差 | `timed1s.c 1.0` ×2 + `verify_counts.py` | 双线程跑 1 秒；生产者到点停，消费者排空残余；两侧末尾快照 + 日志 + 数据库对账 | 两侧快照计数相等且差为 0 |
| M3 吞吐 | `bench_raw.c 1.0` ×2（另报 `timed1s` 记账路径端到端值） | `CLOCK_MONOTONIC` 计时；纯队列 push/pop，取两遍保守的 `items/s` 最小值 | ≥ 3,000,000 元素/秒 |
| M4 结构尺寸 | `size_probe.c` + `nm -S`/`readelf -sW` | 全局实例 `g_queue` 的符号表 OBJECT 尺寸，与驱动内静态 `q`、`sizeof(lq_t)` 互证 | ≤ 256 字节 |

数据路径对齐任务叙述：队列在进程内存中（`static lq_t q`），消费的每条
记录写入 SQLite 数据库（`artifacts/runs/*/consumer.db`，表 `records`，
单事务 + 预编译语句），生产/消费两侧各有日志文件与末尾快照，计数均从
这些落盘产物统计，不依赖线程内自增变量。

## 两段验收报告

- 第一段（单线程功能）：`../artifacts/reports/segment1_functional.md`
- 第二段（ThreadSanitizer 双线程）：`../artifacts/reports/segment2_concurrency_tsan.md`

修复前竞争定位原始日志：`../artifacts/reports/tsan_before_fix.log`
（由 `acceptance/buggy/` 中从基线提交 `4dd898f` 提取的未修复源码构建）。

## 驱动一览

- `func_single.c`：单线程功能驱动（可配 N 与输出目录），逐值校验 + 日志 + DB。
- `stress360.c`：固定 N（默认 360000）双线程压测，M1 与 TSan 段共用。
- `timed1s.c`：定时双线程驱动，M2/M3 端到端口径，带快照/日志/DB。
- `bench_raw.c`：无 I/O 纯队列吞吐微基准，M3 官方口径。
- `size_probe.c`：`sizeof` 打印 + 全局符号实例，M4。
- `verify_counts.py`：四源独立对账（日志行/快照/SQLite），输出 JSON。
- `run_all.sh`：编排上述全部构建、运行、判定并写 `gate_results.tsv`。
