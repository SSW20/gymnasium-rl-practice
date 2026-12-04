"""Chain wk: continue from tk23 (the best all-round model) with steadier training.

wk0..wk23 are copies of tk0..tk23. Each new version trains 4200 rounds per table with a lower learning rate
(0.05 -> 0.01). A new version that loses clearly to its predecessor in the head-to-head is discarded and retrained
with another seed (up to 3 attempts); if every attempt is bad the chain stops there. Environment: repeat 0.5,
combo cap 2.0, 50% scripted opponents in training, guard break 3, dodge punish 4.
Usage: python run_wk.py [count=5]
"""
import json
import subprocess
import sys
import time
import traceback

import selfplay_pool as s

COUNT = int(sys.argv[1]) if len(sys.argv) > 1 else 5
s.PREFIX, s.SOURCE, s.BASE, s.SP_SCALE, s.RAMP, s.HABIT = "wk", "tk", 23, 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP, s.SCRIPTED_SHARE = 0.5, 2.0, 0.5
s.GUARD_BREAK, s.DODGE_PUNISH = 3.0, 4.0
s.ALPHA_START, s.ALPHA_FINAL = 0.05, 0.01
s.OPENING_ROUNDS = s.DEFENSE_ROUNDS = 4200
s.WORKERS, s.MID_EVERY = 6, 600
s.LOG = s.TRAINING / "selfplay_wk_log.md"
s.prepare_base()
s.log(f"
## wk chain started {time.strftime('%Y-%m-%d %H:%M:%S')} (from tk23, alpha 0.05->0.01, 4200 rounds, repeat 0.5, cap 2.0, scripted 0.5, GB3 DP4)")
current = 23
last = max(int(p.name.split("_")[0][2:]) for p in s.MODELS.glob("wk*_opening_q.npy"))
current = max(current, last)
for _ in range(COUNT):
    new = current + 1
    ok = False
    for attempt in range(3):
        try:
            s.SEED_OFFSET = 1000 * attempt
            pool = ",".join(f"wk{i}" for i in range(current + 1))
            s.log(f"- training wk{new} from wk{current} (attempt {attempt + 1}) against pool {pool}")
            opening, defense = s.train_step(current, pool)
            s.install(new, opening, defense)
            result = s.head_to_head(new, current, f"wkeval{new}a{attempt}")
            s.log(f"  - wk{new} vs wk{current} (attempt {attempt + 1}): {json.dumps(result)}")
            if result["new_wins"] >= result["old_wins"] - 15:
                ok = True
                break
            s.log(f"  - wk{new} clearly worse than wk{current}: discarded")
            for p in s.MODELS.glob(f"wk{new}_*"):
                p.unlink()
        except Exception:
            s.log(f"!! wk{new} attempt {attempt + 1} failed: {traceback.format_exc()[-500:]}")
    if not ok:
        s.log(f"!! wk{new}: all attempts were worse or failed; stopping")
        break
    s.log(f"  - wk{new} vs wk0: {json.dumps(s.head_to_head(new, 0, f'wkeval{new}z'))}")
    for mode in (str(new), "scripted"):
        out = subprocess.run([sys.executable, "-B", "near_eval.py", "wk", str(new), mode, "0"],
                             cwd=s.ROOT, capture_output=True, text=True).stdout
        s.log(f"  - wk{new} distribution vs {'pool' if mode != 'scripted' else 'scripted'}: " + out.replace("
", " | "))
    current = new
s.log(f"## wk chain finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
