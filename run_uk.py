"""Chain uk (tk23 as start; guard break for single big attacks and dodge punishment, so that the best attack depends on the opponent type): new environment (-RepeatRead, -ComboTotalCap, scripted opponents in 25% of training rounds).

uk0..uk23 are copies of tk0..tk23; uk24.. are trained here.
Each new version is evaluated greedily against the previous one and vs rk0 (both seats), then reports
its attack distribution vs the pool and vs the scripted archetypes. Usage: python run_rk.py [last=16]
"""
import json
import subprocess
import sys
import time
import traceback

import selfplay_pool as s

LAST = int(sys.argv[1]) if len(sys.argv) > 1 else 28
s.PREFIX, s.SOURCE, s.BASE, s.SP_SCALE, s.RAMP, s.HABIT = "uk", "tk", 23, 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP, s.SCRIPTED_SHARE = 0.5, 2.0, 0.5
s.GUARD_BREAK, s.DODGE_PUNISH = 3.0, 4.0
s.LOG = s.TRAINING / "selfplay_uk_log.md"
s.WORKERS, s.MID_EVERY = 6, 600  # 6 parallel Unreal instances; every count must divide by 6
s.prepare_base()
s.log(f"\n## uk chain started {time.strftime('%Y-%m-%d %H:%M:%S')} (repeat 0.5, combo cap 2.0, scripted share 0.5, guard break 3, dodge punish 4, SP 1.3, ramp, habit)")
for version in range(s.BASE, LAST):
    new = version + 1
    try:
        pool = ",".join(f"uk{i}" for i in range(version + 1))
        if not (s.MODELS / f"uk{new}_opening_q.npy").exists():
            s.log(f"- training uk{new} from uk{version} against pool {pool}")
            opening, defense = s.train_step(version, pool)
            s.install(new, opening, defense)
        done = s.LOG.read_text(encoding="utf-8")
        for old in sorted({version, 0}):
            if f"uk{new} vs uk{old}:" not in done:
                s.log(f"  - uk{new} vs uk{old}: {json.dumps(s.head_to_head(new, old, f'ukeval{new}'))}")
        for mode in (str(new), "scripted"):  # pool of rk0..uk{new-1} / scripted archetypes, greedy
            out = subprocess.run([sys.executable, "-B", "near_eval.py", "uk", str(new), mode if mode == "scripted" else str(new), "0"],
                                 cwd=s.ROOT, capture_output=True, text=True).stdout
            s.log(f"  - uk{new} distribution vs {'pool' if mode != 'scripted' else 'scripted'}: " + out.replace("\n", " | "))
    except Exception:
        s.log(f"!! uk{new} failed: {traceback.format_exc()[-600:]}")
        break
s.log(f"## uk chain finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
