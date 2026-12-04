"""Chain vk (latest uk model as start; much stronger guard break 5 and dodge punishment 8, so that one choice decides the exchange): new environment (-RepeatRead, -ComboTotalCap, scripted opponents in 25% of training rounds).

vk0..vkB are copies of uk0..ukB (B = newest uk model); vk(B+1).. are trained here.
Each new version is evaluated greedily against the previous one and vs rk0 (both seats), then reports
its attack distribution vs the pool and vs the scripted archetypes. Usage: python run_rk.py [last=16]
"""
import json
import subprocess
import sys
import time
import traceback

import selfplay_pool as s

import re as _re
BASE_V = max(int(_re.search(r"uk(\d+)_opening_q", p.name).group(1)) for p in s.MODELS.glob("uk*_opening_q.npy"))
LAST = BASE_V + (int(sys.argv[1]) if len(sys.argv) > 1 else 5)
s.PREFIX, s.SOURCE, s.BASE, s.SP_SCALE, s.RAMP, s.HABIT = "vk", "uk", BASE_V, 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP, s.SCRIPTED_SHARE = 0.5, 2.0, 0.5
s.GUARD_BREAK, s.DODGE_PUNISH = 5.0, 8.0
s.LOG = s.TRAINING / "selfplay_vk_log.md"
s.WORKERS, s.MID_EVERY = 6, 600  # 6 parallel Unreal instances; every count must divide by 6
s.prepare_base()
s.log(f"\n## vk chain started {time.strftime('%Y-%m-%d %H:%M:%S')} (repeat 0.5, combo cap 2.0, scripted share 0.5, guard break 5, dodge punish 8, SP 1.3, ramp, habit)")
for version in range(s.BASE, LAST):
    new = version + 1
    try:
        pool = ",".join(f"vk{i}" for i in range(version + 1))
        if not (s.MODELS / f"vk{new}_opening_q.npy").exists():
            s.log(f"- training vk{new} from vk{version} against pool {pool}")
            opening, defense = s.train_step(version, pool)
            s.install(new, opening, defense)
        done = s.LOG.read_text(encoding="utf-8")
        for old in sorted({version, 0}):
            if f"vk{new} vs vk{old}:" not in done:
                s.log(f"  - vk{new} vs vk{old}: {json.dumps(s.head_to_head(new, old, f'vkeval{new}'))}")
        for mode in (str(new), "scripted"):  # pool of rk0..vk{new-1} / scripted archetypes, greedy
            out = subprocess.run([sys.executable, "-B", "near_eval.py", "vk", str(new), mode if mode == "scripted" else str(new), "0"],
                                 cwd=s.ROOT, capture_output=True, text=True).stdout
            s.log(f"  - vk{new} distribution vs {'pool' if mode != 'scripted' else 'scripted'}: " + out.replace("\n", " | "))
    except Exception:
        s.log(f"!! vk{new} failed: {traceback.format_exc()[-600:]}")
        break
s.log(f"## vk chain finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
