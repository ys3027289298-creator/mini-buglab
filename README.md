# mini-buglab

每个模块有一个实现和一段驱动，跑起来才会暴露问题。

```
make MODE=plain run   # 直接跑（默认 -O2，OPT= 可覆盖）
make MODE=asan  run   # 开地址与未定义检查
make MODE=tsan  run   # 开数据竞争检查
```

## 归并排序（src/sorter.c）

`msort(a, n, tmp)` 按 int32 升序、稳定排序。`tmp` 是长度不小于 `n` 的临时缓冲，传 NULL 时内部只申请一份等长的缓冲。

- 自底向上归并，不递归，栈用量与 `n` 无关；三亿规模在 32KB 栈上也能跑完。
- 只用一份等长于输入的临时缓冲，`msort_rec` 会把内部请求次数与字节数记到 `sorter_alloc_t`，供“临时空间不超过一倍”核验。
- 段边界完全由下标算出，同一批数据排两遍逐元素相同。
- 两段验收分开构建、分开落盘：

```
bash acceptance/run_acceptance.sh
#   SEG-A 大规模退出码      -> artifacts/acceptance/seg_a_scale.log
#   SEG-B 中等规模计时      -> artifacts/acceptance/seg_b_timing.log
```

每项单独一行 `PASS`/`FAIL`，不汇总总分。
