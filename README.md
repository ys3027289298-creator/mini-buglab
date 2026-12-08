# mini-buglab

每个模块有一个实现和一段驱动，跑起来才会暴露问题。

```
make MODE=plain run   # 直接跑
make MODE=asan  run   # 开地址与未定义检查
make MODE=tsan  run   # 开数据竞争检查
```

## strpool 字符串池：结尾符缺陷与四道门验收

`include/strpool.h` 里 `SPLEN=24` 是槽的字符宽度。旧 `spool_intern` 按
`min(strlen(s), SPLEN)` 拷贝且从不写 `'\0'`：放入长度恰好 24 的串时，24 字节槽
被全部占满，结尾符被挤掉；`strlen`/`strcmp` 会越过槽尾把相邻槽的字节算进来
（相邻槽为空时 `strlen` 恰好读回 24，看起来“正常”；相邻槽有内容时长度会读成
24+邻串长度，二次 intern 还可能误判为新串、重复驻留）。存入时不报错，只有读/比较
时才暴露。

修复（`src/strpool.c` + `include/strpool.h`）：

- 每槽按 `SPLEN+1` 字节分配，拷贝后强制 `slots[i][len] = '\0'`，长度 ≤ 24 的串
  在槽内必然带结尾符，比较不再越槽；
- 超过 `SPLEN` 的任意长度串、以及超过 `SPMAX=32` 个槽的去重串，内容落池外的
  字典表（开放寻址哈希 + bump arena，惰性建立并把已有槽迁入哈希），哈希同时索引
  槽内串与字典串，去重仍是“同一串同一地址”；
- `spool_t` 仍是符号表可量的定长池对象（本机 `sizeof = 944` 字节 ≤ 1024），
  字典表堆占用经 `spool_stats()` 单独统计，不计入池上限；
- 新增上层接口 `spool_find` / `spool_compare` / `spool_fini` / `spool_stats`。

四道门各自独立记账，一条命令跑完并把证据落到 `artifacts/`：

```
make strpool-accept          # 等价于 bash acceptance/run_acceptance.sh
```

| 门 | 要求 | 证据 |
|----|------|------|
| 门1 逐串核对 | 长度错误=0、串串带结尾符、内容/比较一致、同址去重；同批连存 10 遍槽镜像完全相同；ASan+UBSan 无报告 | `artifacts/acceptance/record_1_correctness.txt` |
| 门2 单次存入 | 一万次存入计时，≤ 150 ns/次（51 组样本） | `artifacts/acceptance/record_2_store_150ns.txt` |
| 门3 万串批量 | 10000 个不同串 ≤ 2 ms（31 个全新池批量样本，计时后逐串复核） | `artifacts/acceptance/record_3_distinct_2ms.txt` |
| 门4 池尺寸 | `spool_t` 符号 ≤ 1024 字节，`nm -S` / `readelf -s` 实测 | `artifacts/acceptance/record_4_pool_size.txt` |

JSON 账本与分段报告：`artifacts/acceptance/accept_ledger.json`、
`artifacts/reports/{stage1_correctness,stage2_timing,summary}.md`
（由 `tools/report_gen.py` 渲染）。仓库自带的 `tests/test_strpool.c` 已升级为
带断言的回归驱动，三种 `make MODE=*` 模式下均通过；
`acceptance/run_acceptance.sh` 另出 `record_0_make_modes.txt` 留存三模式回归。

验收判据对基线缺陷有“咬合力”：用基线 `4dd898f` 的原始 `strpool.c` 跑同一套
门1/门3 判据，会得到十遍槽快照全部不同、二次 intern 不同址、万串仅存入 32 个、
9968 次返回 NULL（邻槽有串时 24 满槽串的 `strlen` 被读成 41）。
