"""Check that the C++ table boss (no Python link) plays like the Python greedy evaluation.

Usage: python verify_table_boss.py <prefix> <version> <pool_size> [delta]
Runs the 144 withheld scenarios with -BossOpeningTable/-BossDefenseTable against pool tables prefix0..prefix{n-1}
and prints wins/losses/ties; compare with `python near_eval.py <prefix> <version> <pool_size> 0`.
"""
import re
import sys
import time

import selfplay_pool as s

prefix, version, pool_size = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
delta = sys.argv[4] if len(sys.argv) > 4 else "0"
s.PREFIX, s.SP_SCALE, s.RAMP, s.HABIT = prefix, 1.3, True, True
s._port[0] = 9900
s.REPEAT_SCALE, s.COMBO_CAP = 0.5, 2.0
name = f"pp-tableboss-{prefix}{version}"
port = s.next_port()
(s.TRAINING / f"Unreal-{name}.log").unlink(missing_ok=True)
pool = ",".join(f"{prefix}{i}" for i in range(pool_size))
args = s.unreal_args(name, port, 1, pool)
args += [f"-BossOpeningTable={s.MODELS / f'{prefix}{version}_opening.bin'}",
         f"-BossDefenseTable={s.MODELS / f'{prefix}{version}_defense.bin'}", f"-TableDelta={delta}"]
game = s.subprocess.Popen(args, cwd=s.PROJECT.parent, creationflags=s.subprocess.CREATE_NO_WINDOW)
game.wait()
text = (s.TRAINING / f"Unreal-{name}.log").read_text(encoding="utf-8", errors="ignore")
results = [int(m) for m in re.findall(r"Duel round=\d+ result=(\d)", text)][:s.EVAL_ROUNDS]
print(f"{prefix}{version} table boss delta {delta}: games {len(results)} wins {results.count(1)} losses {results.count(0)} "
      f"ties {results.count(2)} ({'TableBoss loaded' if 'TableBoss loaded' in text else 'TABLE NOT LOADED'})")
