"""Chain mk: xk28 plus timing mix-ups (4 Unreal workers).

Same environment as the xk chain (power 1.8, typed counters, scripted 0.6, GB3 DP4). New: -MixDecisions. Right after
an opening attack starts, the boss picks how to play its first blow from a mix table (normal / delay: hold the cocked
wind-up 0.35-0.7 s and snap out / feint: hold, pull back, let the attack go), learned together with the opening table.
Attacks with a wind-up to hold (first blow 0.4 s or later) ask for their first blow; combos with a quick first blow ask
for their second (delay = pause before it, feint = cut the combo before it). A fifth scripted archetype (-ParryReader)
commits to a parry timed to each blow's normal tempo and is left open for 0.4 s when it catches nothing; it waits for the
boss (attacks only to counter a parry, or after 1.5 s without a boss attack). mk0..mk28 are copies of xk0..xk28 (no mix table:
they play every first blow normally). A new version that loses clearly to its predecessor is retrained with another
seed (up to 3 attempts), otherwise the chain stops. "Clearly worse" looks at the boss side only (the duel boss is
what the player meets): the new boss's wins against the old opponent may trail the old boss's wins against the new
opponent by at most 15 of 144, and its wins against the five scripted types (parry reader included) may trail the old
version's by at most 15 of 288.
Usage: python run_mk.py [count=5]
"""
import json
import re
import subprocess
import sys
import time
import traceback

import selfplay_pool as s

COUNT = int(sys.argv[1]) if len(sys.argv) > 1 else 5
s.PREFIX, s.SOURCE, s.BASE, s.SP_SCALE, s.RAMP, s.HABIT = "mk", "xk", 28, 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP, s.SCRIPTED_SHARE = 0.5, 2.0, 0.6
s.GUARD_BREAK, s.DODGE_PUNISH, s.OPP_POWER, s.TYPED = 3.0, 4.0, 1.8, True
s.OPENING_ROUNDS = s.DEFENSE_ROUNDS = 3600
s.WORKERS, s.MID_EVERY = 4, 600
s.MIX = True
s.READER = True  # fifth scripted archetype: parries every blow at its normal tempo, whiffs on delays and feints
s.LOG = s.TRAINING / "selfplay_mk_log.md"
s.prepare_base()
s.log(f"\n## mk chain started {time.strftime('%Y-%m-%d %H:%M:%S')} (from xk28 + mix-ups, 4 workers, 3600 rounds, power 1.8, "
      "typed counters, scripted 0.6, GB3 DP4, patient parry reader, combo mix-ups, boss-side gate)")
scripted_cache = {}


def scripted(version):
    """Boss vs the five scripted types (near_eval, 288 games): (wins, report text)."""
    if version not in scripted_cache:
        out = subprocess.run([sys.executable, "-B", "near_eval.py", "mk", str(version), "scripted", "0"],
                             cwd=s.ROOT, capture_output=True, text=True).stdout
        scripted_cache[version] = (int(re.search(r"win (\d+)/", out).group(1)), out)
    return scripted_cache[version]


current = max(28, max(int(p.name.split("_")[0][2:]) for p in s.MODELS.glob("mk*_opening_q.npy")))
for _ in range(COUNT):
    new = current + 1
    ok = False
    for attempt in range(3):
        try:
            s.SEED_OFFSET = 1000 * attempt
            pool = ",".join(f"mk{i}" for i in range(current + 1))
            s.log(f"- training mk{new} from mk{current} (attempt {attempt + 1}) against pool {pool}")
            opening, defense = s.train_step(current, pool)
            s.install(new, opening, defense, s.LAST_MIX)
            mix = json.loads((s.LAST_MIX.parent / "results.json").read_text()).get("mix_choices", {})
            s.log(f"  - mk{new} mix choices (normal/delay/feint): {json.dumps(mix)}")
            result = s.head_to_head(new, current, f"mkeval{new}a{attempt}")
            s.log(f"  - mk{new} vs mk{current} (attempt {attempt + 1}): {json.dumps(result)}")
            boss_new, boss_old = result["as_boss"][0], result["as_opponent"][1]
            ok_boss = boss_new >= boss_old - 15
            s.log(f"  - boss side: mk{new} {boss_new} wins vs mk{current} {boss_old} wins ({'ok' if ok_boss else 'worse'})")
            if ok_boss:
                (sn, _), (so, _) = scripted(new), scripted(current)
                s.log(f"  - vs scripted: mk{new} {sn}/288 vs mk{current} {so}/288 ({'ok' if sn >= so - 15 else 'worse'})")
                if sn >= so - 15:
                    ok = True
                    break
                scripted_cache.pop(new, None)
            s.log(f"  - mk{new} clearly worse than mk{current}: discarded")
            for p in s.MODELS.glob(f"mk{new}_*"):
                p.unlink()
        except Exception:
            s.log(f"!! mk{new} attempt {attempt + 1} failed: {traceback.format_exc()[-500:]}")
    if not ok:
        s.log(f"!! mk{new}: all attempts were worse or failed; stopping")
        break
    s.log(f"  - mk{new} vs mk28 (= xk28): {json.dumps(s.head_to_head(new, 28, f'mkeval{new}x'))}")
    for mode in (str(new), "scripted"):
        out = scripted(new)[1] if mode == "scripted" else subprocess.run(
            [sys.executable, "-B", "near_eval.py", "mk", str(new), mode, "0"], cwd=s.ROOT, capture_output=True, text=True).stdout
        s.log(f"  - mk{new} distribution vs {'pool' if mode != 'scripted' else 'scripted'}: " + out.replace("\n", " | "))
    current = new
s.log(f"## mk chain finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
