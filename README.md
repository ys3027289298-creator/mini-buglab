# mini-buglab

每个模块有一个实现和一段驱动，跑起来才会暴露问题。

```
make MODE=plain run   # 直接跑
make MODE=asan  run   # 开地址与未定义检查
make MODE=tsan  run   # 开数据竞争检查
```

> 注：本仓库是“带运行时缺陷的模块”集合，bufpool/hashtab/refcnt 等模块的失败是各自
> 独立的既有缺陷。WSL2 6.x 内核下 ThreadSanitizer 会因 `unexpected memory mapping`
> 直接退出（exit 66），属环境兼容问题，与代码无关。

## walker：目录树遍历的栈溢出修复

### 缺陷
`src/walker.c` 原先用递归解析扁平树串，遇到深链时每层递归压一个 C 栈帧，深度上去就
栈溢出（ASAN 下 2MB 栈约 7000 层、8MB 栈约 27600 层崩；现场 `sp` 落在 `walk_rec`
递归帧）。同深度的扁平宽树只有几层深，始终能走完，证明问题在递归深度而非节点总数。

### 修复
改成**显式栈**：每个“递归帧”作为 `struct frame` 放进 `realloc` 增长的堆数组，
`/` 压栈下钻、本层解析完弹栈。C 调用栈只剩外层常数帧（实测约 2 帧、256 字节），
与树深完全解耦；遍历顺序与递归版逐节点一致（见 `tests/walker_parity.c`）。

### 验收（四组指标各自独立记账，破一组只作废一组）
```
make MODE=plain walker-accept     # 跑全部指标并生成报告
make MODE=plain walker-diag       # 探针：实测每层栈帧字节数
```

| 指标 | 要求 | 实测 |
|------|------|------|
| m1 深链 | 1 万层走完，访问数−节点总数=0，退出码=0 | 差 0，exit 0 |
| m2 十万节点 | ≤ 40 ms（55 ms 为显式栈权衡上限，不接受栈溢出） | < 1 ms |
| m3 一万节点 | ≤ 4 ms（与最大规模组分开记） | < 0.1 ms |
| m4 递归深度 | ≤ 1024 层，运行时读栈指针测算 | 2 帧 |
| 确定性 | 同树两遍访问顺序完全相同 | 一致 |

产物：
- `artifacts/reports/`：`stage1_deep_chain.md`（段1 深链）、`stage2_timing.md`
  （段2 计时）、`summary.md`（四组总览）、`diagnosis.md`（崩溃现场）、
  `accept_ledger.json`（机器可读账本）。
- `artifacts/store/`：`dir_table.tsv`（节点目录表 seq/depth/name）、
  `level_counts.tsv`（每层节点数）。

### 服务端 + 前端
遍历在服务端完成并落目录表，前端按层级渲染：
```
make MODE=plain build/plain/walker_server
./build/plain/walker_server 8099 "root/home,etc,var/usr/bin,lib" artifacts/store
# GET /            前端按层级渲染（带每层节点数条形图）
# GET /api/levels  每层节点数 JSON
# GET /api/nodes   目录表全量 JSON
# GET /health      存活探针
```
