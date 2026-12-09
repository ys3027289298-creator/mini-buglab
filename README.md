# mini-buglab

每个模块有一个实现和一段驱动，跑起来才会暴露问题。

```
make MODE=plain run   # 直接跑
make MODE=asan  run   # 开地址与未定义检查
make MODE=tsan  run   # 开数据竞争检查
```

## tracker 四项验收

`src/tracker.c` 修复“销号只清 alive、保留 ptr”导致的旧地址残留/同对象双槽问题后，
四项指标（旧地址销号不可查、存活数与两遍一致、10 万次交替 ≤25ms、表结构 ≤2048B 符号表量）
由独立验收脚本一键测量并落盘两份段报告：

```
bash acceptance/run_acceptance.sh
# 报告：artifacts/tracker/segment1_alive_report.md（段一：存活数统计）
#       artifacts/tracker/segment2_stress_report.md（段二：交替压测 + 符号尺寸）
# 总账：artifacts/tracker/acceptance_ledger.json / VERDICTS.txt
```

`tests/test_tracker.c` 同时是四项目标回归驱动，三种 MODE 下均退出 0
（TSan 在 WSL2 6.18 内核上需 `setarch x86_64 -R` 关闭 ASLR 运行）。
