#!/usr/bin/env python3
"""独立对账：从生产侧日志、消费侧日志、两侧末尾快照、SQLite 数据库
四个来源统计同一次队列压测的元素数，要求全部相等且序号连续。

用法: python3 -I verify_counts.py --dir <run_dir> [--expect N]
退出码 0 表示四个口径完全一致且（给出 --expect 时）等于 N。
"""
import argparse
import json
import os
import re
import sqlite3
import sys


def count_tagged(path: str, tag: str):
    n = 0
    seqs = []
    if not os.path.exists(path):
        return None, seqs
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.match(rf"^{tag}\s+(-?\d+)\s*$", line)
            if m:
                n += 1
                seqs.append(int(m.group(1)))
    return n, seqs


def read_snapshot(path: str):
    if not os.path.exists(path):
        return None
    d = {}
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            if "=" in line:
                k, v = line.strip().split("=", 1)
                d[k] = v
    return int(d.get("count", "-1"))


def db_counts(path: str):
    if not os.path.exists(path):
        return None
    uri = "file:" + path.replace("?", "%3F") + "?mode=ro"
    con = sqlite3.connect(uri, uri=True)
    try:
        cur = con.execute(
            "SELECT COUNT(*), COUNT(DISTINCT seq), MIN(seq), MAX(seq) "
            "FROM records")
        total, distinct, mn, mx = cur.fetchone()
        # 序号集合必须恰好是 0..total-1（无丢失/重复/乱序缺口）
        gaps = con.execute(
            "SELECT COUNT(*) FROM records WHERE seq < 0 OR seq >= ?",
            (total,)).fetchone()[0]
        return {"rows": total, "distinct": distinct, "min": mn, "max": mx,
                "out_of_range": gaps}
    finally:
        con.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dir", required=True)
    ap.add_argument("--expect", type=int, default=None)
    args = ap.parse_args()
    d = args.dir

    p_log, p_seqs = count_tagged(os.path.join(d, "producer.log"), "P")
    c_log, c_seqs = count_tagged(os.path.join(d, "consumer.log"), "C")
    p_snap = read_snapshot(os.path.join(d, "producer.snapshot"))
    c_snap = read_snapshot(os.path.join(d, "consumer.snapshot"))
    db = db_counts(os.path.join(d, "consumer.db"))

    result = {
        "dir": d,
        "producer_log_lines": p_log,
        "consumer_log_lines": c_log,
        "producer_snapshot_count": p_snap,
        "consumer_snapshot_count": c_snap,
        "database": db,
        "producer_seq_contiguous": p_seqs == list(range(len(p_seqs))),
        "consumer_seq_contiguous": c_seqs == list(range(len(c_seqs))),
    }

    values = [p_log, c_log, p_snap, c_snap]
    if db is not None:
        values.append(db["rows"])
    result["all_four_sources_equal"] = all(v == values[0] for v in values) and values[0] is not None
    result["seq_integrity"] = (
        result["producer_seq_contiguous"] and result["consumer_seq_contiguous"]
        and db is not None and db["distinct"] == db["rows"]
        and db["min"] == 0 and db["max"] == db["rows"] - 1
        and db["out_of_range"] == 0)
    if args.expect is not None:
        result["expect"] = args.expect
        result["matches_expect"] = values[0] == args.expect

    ok = result["all_four_sources_equal"] and result["seq_integrity"]
    if args.expect is not None:
        ok = ok and result["matches_expect"]
    result["VERDICT"] = "PASS" if ok else "FAIL"
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
