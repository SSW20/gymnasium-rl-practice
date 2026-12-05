"""Chain sk (rk16 as start, harsher environment): new environment (-RepeatRead, -ComboTotalCap, scripted opponents in 25% of training rounds).

sk0..sk16 are copies of rk0..rk16; sk17.. are trained here.
Each new version is evaluated greedily against the previous one and vs rk0 (both seats), then reports
its attack distribution vs the pool and vs the scripted archetypes. Usage: python run_rk.py [last=16]
"""
import json
import subprocess
import sys
import time
import traceback

import selfplay_pool as s

LAST = int(sys.argv[1]) if len(sys.argv) > 1 else 21
s.PREFIX, s.SOURCE, s.BASE, s.SP_SCALE, s.RAMP, s.HABIT = "sk", "rk", 16, 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP, s.SCRIPTED_SHARE = 0.5, 2.0, 0.25
s.LOG = s.TRAINING / "selfplay_sk_log.md"
s.prepare_base()
s.log(f"\n## sk chain started {time.strftime('%Y-%m-%d %H:%M:%S')} (repeat 0.5, combo cap 2.0, scripted share 0.25, SP 1.3, ramp, habit)")
for version in range(s.BASE, LAST):
    new = version + 1
    try:
        pool = ",".join(f"sk{i}" for i in range(version + 1))
        if not (s.MODELS / f"sk{new}_opening_q.npy").exists():
            s.log(f"- training sk{new} from sk{version} against pool {pool}")
            opening, defense = s.train_step(version, pool)
            s.install(new, opening, defense)
        done = s.LOG.read_text(encoding="utf-8")
        for old in sorted({version, 0}):
            if f"sk{new} vs sk{old}:" not in done:
                s.log(f"  - sk{new} vs sk{old}: {json.dumps(s.head_to_head(new, old, f'skeval{new}'))}")
        for mode in (str(new), "scripted"):  # pool of rk0..sk{new-1} / scripted archetypes, greedy
            out = subprocess.run([sys.executable, "-B", "near_eval.py", "sk", str(new), mode if mode == "scripted" else str(new), "0"],
                                 cwd=s.ROOT, capture_output=True, text=True).stdout
            s.log(f"  - sk{new} distribution vs {'pool' if mode != 'scripted' else 'scripted'}: " + out.replace("\n", " | "))
    except Exception:
        s.log(f"!! sk{new} failed: {traceback.format_exc()[-600:]}")
        break
s.log(f"## sk chain finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
