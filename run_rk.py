"""Chain rk: new environment (-RepeatRead, -ComboTotalCap, scripted opponents in 25% of training rounds).

rk0..rk11 are copies of fv0..fv11 (expanded to the 48-slot opening state); rk12.. are trained here.
Each new version is evaluated greedily against the previous one and vs rk0 (both seats), then reports
its attack distribution vs the pool and vs the scripted archetypes. Usage: python run_rk.py [last=16]
"""
import json
import subprocess
import sys
import time
import traceback

import selfplay_pool as s

LAST = int(sys.argv[1]) if len(sys.argv) > 1 else 16
s.PREFIX, s.SOURCE, s.BASE, s.SP_SCALE, s.RAMP, s.HABIT = "rk", "fv", 11, 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP, s.SCRIPTED_SHARE = 0.7, 3.0, 0.25
s.LOG = s.TRAINING / "selfplay_rk_log.md"
s.prepare_base()
s.log(f"\n## rk chain started {time.strftime('%Y-%m-%d %H:%M:%S')} (repeat 0.7, combo cap 3.0, scripted share 0.25, SP 1.3, ramp, habit)")
for version in range(s.BASE, LAST):
    new = version + 1
    try:
        pool = ",".join(f"rk{i}" for i in range(version + 1))
        if not (s.MODELS / f"rk{new}_opening_q.npy").exists():
            s.log(f"- training rk{new} from rk{version} against pool {pool}")
            opening, defense = s.train_step(version, pool)
            s.install(new, opening, defense)
        done = s.LOG.read_text(encoding="utf-8")
        for old in sorted({version, 0}):
            if f"rk{new} vs rk{old}:" not in done:
                s.log(f"  - rk{new} vs rk{old}: {json.dumps(s.head_to_head(new, old, f'rkeval{new}'))}")
        for mode in (str(new), "scripted"):  # pool of rk0..rk{new-1} / scripted archetypes, greedy
            out = subprocess.run([sys.executable, "-B", "near_eval.py", "rk", str(new), mode if mode == "scripted" else str(new), "0"],
                                 cwd=s.ROOT, capture_output=True, text=True).stdout
            s.log(f"  - rk{new} distribution vs {'pool' if mode != 'scripted' else 'scripted'}: " + out.replace("\n", " | "))
    except Exception:
        s.log(f"!! rk{new} failed: {traceback.format_exc()[-600:]}")
        break
s.log(f"## rk chain finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
