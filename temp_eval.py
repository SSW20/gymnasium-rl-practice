"""Evaluate one version as boss against the whole pool with softmax temperatures T (0 = greedy).

Usage: python temp_eval.py <prefix> <version> <pool_size> <T> [T ...]
"""
import collections
import json
import math
import re
import sys
import time

import selfplay_pool as s

prefix, version, pool_size = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
temps = [float(t) for t in sys.argv[4:]]
s.PREFIX, s.SP_SCALE, s.RAMP = prefix, 1.3, True
pool = ",".join(f"{prefix}{i}" for i in range(pool_size))
for T in temps:
    name = f"pp-temp{T}-{prefix}{version}"
    port = s.next_port()
    run = s.TRAINING / "runs" / f"duel-{name}-{time.strftime('%Y%m%d-%H%M%S')}"
    learner = [run, s.MODELS / f"{prefix}{version}_defense_q.npy", "--play", s.MODELS / f"{prefix}{version}_opening_q.npy",
               "--eval-rounds", s.EVAL_ROUNDS, "--port", port, "--temperature", T]
    (s.TRAINING / f"Unreal-{name}.log").unlink(missing_ok=True)
    s.finish([s.run_pair(name, learner, s.unreal_args(name, port, 1, pool), port)])
    text = (s.TRAINING / f"Unreal-{name}.log").read_text(encoding="utf-8", errors="ignore")
    results = [int(m) for m in re.findall(r"Duel round=\d+ result=(\d)", text)][:s.EVAL_ROUNDS]
    wins, losses = results.count(1), results.count(0)
    acts = collections.Counter(int(a) for a in re.findall(r"kind=0 action=(\d+)", text) if int(a) >= 5)
    n = sum(acts.values())
    ent = -sum(c / n * math.log(c / n) for c in acts.values()) / math.log(18) if n else 0
    top = ", ".join(f"{a}:{c / n:.0%}" for a, c in acts.most_common(5))
    print(f"T={T:<4} win {wins}/{len(results)} loss {losses} draw {len(results) - wins - losses}  entropy {ent:.2f}  top {top}", flush=True)
