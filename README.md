# mini-buglab

每个模块有一个实现和一段驱动，跑起来才会暴露问题。

```
make MODE=plain run   # 直接跑
make MODE=asan  run   # 开地址与未定义检查
make MODE=tsan  run   # 开数据竞争检查
```

## merger：有序序列合并的越界写修复与四项验收

`src/merger.c` 的 `merge_sorted` 把两段升序序列合并进 `out`，约定 `cap` 是
`out` 缓冲真实可写的 `int32_t` 元素个数，`na+nb > cap` 时返回 0 且不写。

植入缺陷在驱动侧的容量虚报：旧 `tests/test_merger.c` 给只有 1 个元素的
`int32_t tiny[1]` 却传 `cap=8`，容量判断被绕过，7 个元素越界写进 1 元素
缓冲。ASan 报 `heap/stack-buffer-overflow`（写点在归并写语句
`src/merger.c:11`，调用点在驱动），无检查工具时后半段结果是乱值、
两遍运行可能不一致。

修复落在容量契约两端：

- 调用方按缓冲真实大小传容量（数组 `sizeof(arr)/sizeof(arr[0])`，
  堆缓冲传分配元素数），小缓冲不足时接受返回 0、零写入；
- 被调方做防 `size_t` 回绕的长度统计与严格 `need > cap` 判定、
  空指针防护；合并直接写入 `out`，不申请临时缓冲。

一键跑两段验收（检查工具段 + 计时/分配记录段，逐项独立记账，可重复执行）：

```
bash acceptance/run_acceptance.sh
```

产物：

- `artifacts/acceptance/seg_a_bug_repro.log`：修复前源码在 ASan 下的
  堆越界报告 + `addr2line` 故障地址回行号（证据对照件在
  `acceptance/attic/merger_buggy.c`，与基线 4dd898f 的 `src/merger.c` 一致）；
- `artifacts/acceptance/seg_a_check.log`：修复后 ASan+UBSan 下
  2048 组随机对的计数不变量 / oracle 序列比对 / 65 对两遍一致性 /
  2012 个小缓冲契约检查，零失败；
- `artifacts/acceptance/record_0_make_modes.txt`：Makefile plain/asan/tsan
  三种模式下 `test_merger` 回归均 PASS；
- `artifacts/acceptance/seg_b_timing.log` 与 `accept_ledger.json`：
  第二项（七元素+一次空输入总耗时 ≤ 3 µs，实测中位约 21 ns）、
  新增容量检查路径（约 3 ns/次，线 200 ns）、第三项（十万次批量计时）、
  第四项（`--wrap` 分配记录：合并路径临时分配 0 B ≤ 输出长度一半 14 B）；
- `artifacts/reports/stage1_checker.md`、`stage2_timing.md`、`summary.md`：
  两段报告与四项总览。

注意：题面第三项字面阈值“十万次七元素合并 ≤ 8 µs”折合 0.08 ns/次，
低于单周期物理下限；本机（AMD Ryzen 7 9700X）真实批量中位约 243 µs
（约 2.4 ns/次）。账本严格保留字面 FAIL，并给出自洽校正口径
（80 ns/次或总量 8 ms）下的 PASS 对照，逐项判定、不互相抵扣。
