"""Chain tk (sk18 as start; scripted archetypes made extreme and 50% of training rounds): new environment (-RepeatRead, -ComboTotalCap, scripted opponents in 25% of training rounds).

tk0..tk18 are copies of sk0..sk18; tk19.. are trained here.
Each new version is evaluated greedily against the previous one and vs rk0 (both seats), then reports
its attack distribution vs the pool and vs the scripted archetypes. Usage: python run_rk.py [last=16]
"""
import json
import subprocess
import sys
import time
import traceback

import selfplay_pool as s

LAST = int(sys.argv[1]) if len(sys.argv) > 1 else 23
s.PREFIX, s.SOURCE, s.BASE, s.SP_SCALE, s.RAMP, s.HABIT = "tk", "sk", 18, 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP, s.SCRIPTED_SHARE = 0.5, 2.0, 0.5
s.HARD = True
s.LOG = s.TRAINING / "selfplay_tk_log.md"
s.WORKERS, s.MID_EVERY = 6, 600  # 6 parallel Unreal instances; every count must divide by 6
s.prepare_base()
s.log(f"\n## tk chain started {time.strftime('%Y-%m-%d %H:%M:%S')} (repeat 0.5, combo cap 2.0, scripted share 0.5, hard opponents, SP 1.3, ramp, habit)")
for version in range(s.BASE, LAST):
    new = version + 1
    try:
        pool = ",".join(f"tk{i}" for i in range(version + 1))
        if not (s.MODELS / f"tk{new}_opening_q.npy").exists():
            s.log(f"- training tk{new} from tk{version} against pool {pool}")
            opening, defense = s.train_step(version, pool)
            s.install(new, opening, defense)
        done = s.LOG.read_text(encoding="utf-8")
        for old in sorted({version, 0}):
            if f"tk{new} vs tk{old}:" not in done:
                s.log(f"  - tk{new} vs tk{old}: {json.dumps(s.head_to_head(new, old, f'tkeval{new}'))}")
        for mode in (str(new), "scripted"):  # pool of rk0..tk{new-1} / scripted archetypes, greedy
            out = subprocess.run([sys.executable, "-B", "near_eval.py", "tk", str(new), mode if mode == "scripted" else str(new), "0"],
                                 cwd=s.ROOT, capture_output=True, text=True).stdout
            s.log(f"  - tk{new} distribution vs {'pool' if mode != 'scripted' else 'scripted'}: " + out.replace("\n", " | "))
    except Exception:
        s.log(f"!! tk{new} failed: {traceback.format_exc()[-600:]}")
        break
s.log(f"## tk chain finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
