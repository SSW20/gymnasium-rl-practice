"""mk31 = mk30's opening and mix tables + a defense table trained for them (mk30 used mk29's defense table).

Same environment as the mk chain (patient parry reader, combo mix-ups, dodge attacks never mix, special attacks mix by
charging longer). The defense table starts from mk30's (= mk29's) and trains against pool mk0..mk30 with mk30's opening
and mix tables fixed; then mk31 vs mk30 head to head and the scripted check.
Usage: python run_mk30_def.py
"""
import json
import subprocess
import sys
import time

import numpy as np

import selfplay_pool as s

s.PREFIX, s.SOURCE, s.BASE, s.SP_SCALE, s.RAMP, s.HABIT = "mk", "xk", 28, 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP, s.SCRIPTED_SHARE = 0.5, 2.0, 0.6
s.GUARD_BREAK, s.DODGE_PUNISH, s.OPP_POWER, s.TYPED = 3.0, 4.0, 1.8, True
s.DEFENSE_ROUNDS = 3600
s.WORKERS, s.MID_EVERY = 4, 600
s.MIX = True
s.READER = True
s.LOG = s.TRAINING / "selfplay_mk_log.md"
M = s.MODELS
s.log(f"\n## mk31 defense run started {time.strftime('%Y-%m-%d %H:%M:%S')} (mk30 opening + mix fixed, defense from mk30, pool mk0..mk30)")
stamp = time.strftime("%Y%m%d-%H%M%S")
name = "pp-mk31-def"
port = s.next_port(s.WORKERS)
run = s.TRAINING / "runs" / f"duel-{name}-{stamp}"
learner = [run, M / "mk30_defense_q.npy", "--opening", M / "mk30_opening_q.npy", "--train-defense", "--rounds", s.DEFENSE_ROUNDS,
           "--eval-rounds", s.EVAL_ROUNDS, "--mid-every", s.MID_EVERY, "--mid-rounds", s.EVAL_ROUNDS,
           "--collapse-share", 1.01, "--alpha-start", s.ALPHA_START, "--alpha-final", s.ALPHA_FINAL, "--epsilon-start", 0.25,
           "--optimistic", 0.15, "--seed", 181, "--port", port, "--workers", s.WORKERS, "--mix", M / "mk30_mix_q.npy"]
pool = ",".join(f"mk{i}" for i in range(31))
s.finish([s.run_multi(name, learner, [s.unreal_args(name, port, s.DEFENSE_ROUNDS, pool, s.MID_EVERY, s.EVAL_ROUNDS, i, s.WORKERS, True)
                                      for i in range(s.WORKERS)])])
s.install(31, M / "mk30_opening_q.npy", run / "defense_q.npy", M / "mk30_mix_q.npy")
s.log(f"  - mk31 installed (defense from {run.name})")
s.log(f"  - mk31 vs mk30: {json.dumps(s.head_to_head(31, 30, 'mkeval31d'))}")
out = subprocess.run([sys.executable, "-B", "near_eval.py", "mk", "31", "scripted", "0"], cwd=s.ROOT, capture_output=True, text=True).stdout
s.log("  - mk31 distribution vs scripted: " + out.replace("\n", " | "))
s.log(f"## mk31 defense run finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
