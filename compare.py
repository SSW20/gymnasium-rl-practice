"""Head-to-head of tk23 against other models (both seats, 144 games each) in two environments.

All models are copied into prefix 'cmp': cmp0 = tk23, cmp1 = uk24, cmp2 = uk25, cmp3 = rk16, cmp4 = fv11.
Env A is the uk environment (guard break 3, dodge punish 4); env B is the tk environment (neither).
"""
import json
import time

import numpy as np

import selfplay_pool as s

SOURCES = ["tk23", "uk24", "uk25", "rk16", "fv11"]
s.PREFIX, s.SP_SCALE, s.RAMP, s.HABIT = "cmp", 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP = 0.5, 2.0
s.WORKERS = 1
s._port[0] = 9900
s.LOG = s.TRAINING / "compare_tk23_log.md"
for i, name in enumerate(SOURCES):
    if not (s.MODELS / f"cmp{i}_opening.bin").exists():
        s.install(i, s.MODELS / f"{name}_opening_q.npy", s.MODELS / f"{name}_defense_q.npy")
s.log(f"\n## compare started {time.strftime('%Y-%m-%d %H:%M:%S')}")
plan = [("A uk env (GB3 DP4)", 3.0, 4.0, [1, 2, 3, 4]), ("B tk env (no GB/DP)", 0.0, 0.0, [2, 3])]
for label, gb, dp, opponents in plan:
    s.GUARD_BREAK, s.DODGE_PUNISH = gb, dp
    for old in opponents:
        result = s.head_to_head(0, old, f"cmp{label[0]}{old}")
        result["tk23_vs"] = SOURCES[old]
        s.log(f"  - env {label}: tk23 vs {SOURCES[old]}: {json.dumps(result)}")
s.log(f"## compare finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
