# mini-buglab

每个模块有一个实现和一段驱动，跑起来才会暴露问题。

```
make MODE=plain run   # 直接跑
make MODE=asan  run   # 开地址与未定义检查
make MODE=tsan  run   # 开数据竞争检查
```

## hashtab：扩容丢键缺陷的修复与验收

`src/hashtab.c` 是链式扩容哈希表（64 键、连续扩容场景）。原实现的
`htab_grow` 把 `buckets_n` 翻倍到 128，但内嵌桶数组只有 `buckets[8]`，
且扩容条件写反，导致重挂写下标越界、踩踏相邻 `pool[]`，表现为丢键、
链环死循环、段错误，并被 `-fsanitize=bounds` 在扩容处拦下。

修复后的不变量：`buckets_n` 永远不超过桶数组声明容量
`HTAB_BUCKET_CAP`（默认 `HBUCKETS_INIT(8) << HTAB_GROW_STEPS(8) = 2048`，
恰好覆盖连续 8 次翻倍）；扩容先清空整个桶数组，再按新桶数把池中元素
逐个重新挂链；新增 `htab_verify()` 校验桶数/下标归属/链环/计数。
`sizeof(htab_t)=20488 B ≈ 20.01 KiB`，低于 24 KiB 上限。

两段验收与四个指标的一键复现：

```
bash scripts/acceptance.sh
```

产物：

- `artifacts/stage1_traversal_count_report.md` — 第一段：遍历脚本统计键数 = 写入键数（64/64）
- `artifacts/stage2_grow_check_report.md` — 第二段：检查工具(ASan+UBSan)跑连续 8 次扩容，逐轮键集合摘要相同
- `artifacts/metrics_summary.md` / `metrics.json` — 四个指标各一条线（键数相等 / 8 连扩一致 / 查询 p99≤300ns / 结构符号表尺寸≤24KiB）
- `artifacts/evidence/` — 原始日志、JSON、对照表、符号表尺寸输出、修复前复现证据（`before/`）

单独运行：

```
python3 -I scripts/hashtab_ffi.py                 # 第一段：遍历计数（ctypes 走上层接口）
python3 -I scripts/size_metric.py                  # 指标4：nm/readelf 量符号尺寸 + 容量曲线
gcc -O2 -Iinclude scripts/grow_check.c src/hashtab.c -o /tmp/grow_check
/tmp/grow_check --keys 64 --rounds 8 --json /tmp/stage2.json   # 第二段
gcc -O2 -Iinclude scripts/bench_latency.c src/hashtab.c -o /tmp/bench
/tmp/bench 2000000 /tmp/latency.json               # 指标3：分位延迟
/tmp/grow_check --stress 600                       # 10 分钟压测
```
