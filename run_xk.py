"""Chain xk: continue from tk23 in a harder type-dependent environment (4 Unreal workers).

xk0..xk23 are copies of tk0..tk23. Scripted archetypes now hit 1.8x as hard (-OppPower), counter much faster
(-TypedCounter: turtle/punisher right after the boss attack, dodger right after its dodge, aggressor twice as often)
and make up 60% of the training rounds, so a single favourite attack no longer wins against every type.
Other environment: repeat 0.5, combo cap 2.0, guard break 3, dodge punish 4. A new version that loses clearly to its
predecessor in the head-to-head is retrained with another seed (up to 3 attempts), otherwise the chain stops.
Usage: python run_xk.py [count=6]
"""
import json
import subprocess
import sys
import time
import traceback

import selfplay_pool as s

COUNT = int(sys.argv[1]) if len(sys.argv) > 1 else 6
s.PREFIX, s.SOURCE, s.BASE, s.SP_SCALE, s.RAMP, s.HABIT = "xk", "tk", 23, 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP, s.SCRIPTED_SHARE = 0.5, 2.0, 0.6
s.GUARD_BREAK, s.DODGE_PUNISH, s.OPP_POWER, s.TYPED = 3.0, 4.0, 1.8, True
s.OPENING_ROUNDS = s.DEFENSE_ROUNDS = 3600
s.WORKERS, s.MID_EVERY = 4, 600
s.LOG = s.TRAINING / "selfplay_xk_log.md"
s.prepare_base()
s.log(f"\n## xk chain started {time.strftime('%Y-%m-%d %H:%M:%S')} (from tk23, 4 workers, 3600 rounds, power 1.8, "
      "typed counters, scripted 0.6, GB3 DP4)")
current = max(23, max(int(p.name.split("_")[0][2:]) for p in s.MODELS.glob("xk*_opening_q.npy")))
for _ in range(COUNT):
    new = current + 1
    ok = False
    for attempt in range(3):
        try:
            s.SEED_OFFSET = 1000 * attempt
            pool = ",".join(f"xk{i}" for i in range(current + 1))
            s.log(f"- training xk{new} from xk{current} (attempt {attempt + 1}) against pool {pool}")
            opening, defense = s.train_step(current, pool)
            s.install(new, opening, defense)
            result = s.head_to_head(new, current, f"xkeval{new}a{attempt}")
            s.log(f"  - xk{new} vs xk{current} (attempt {attempt + 1}): {json.dumps(result)}")
            if result["new_wins"] >= result["old_wins"] - 15:
                ok = True
                break
            s.log(f"  - xk{new} clearly worse than xk{current}: discarded")
            for p in s.MODELS.glob(f"xk{new}_*"):
                p.unlink()
        except Exception:
            s.log(f"!! xk{new} attempt {attempt + 1} failed: {traceback.format_exc()[-500:]}")
    if not ok:
        s.log(f"!! xk{new}: all attempts were worse or failed; stopping")
        break
    s.log(f"  - xk{new} vs tk23: {json.dumps(s.head_to_head(new, 23, f'xkeval{new}t'))}")
    for mode in (str(new), "scripted"):
        out = subprocess.run([sys.executable, "-B", "near_eval.py", "xk", str(new), mode, "0"],
                             cwd=s.ROOT, capture_output=True, text=True).stdout
        s.log(f"  - xk{new} distribution vs {'pool' if mode != 'scripted' else 'scripted'}: " + out.replace("\n", " | "))
    current = new
s.log(f"## xk chain finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
