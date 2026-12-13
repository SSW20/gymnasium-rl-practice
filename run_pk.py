"""Chain pk: mk31 plus the punish of a bitten mix-up (4 Unreal workers).

Same environment as the mk chain (power 1.8, typed counters, scripted 0.6, GB3 DP4, mix table, patient parry reader).
New: -MixPunish. When the opponent presses defense while the boss holds a delayed strike or a feint (or just before the
hold), the boss keeps holding until that press's parry window has run out (and at least 0.1 s after the press), then
snaps the held blow out; a feint becomes a strike. A guard held on from the press is up by then and blocks it; the parry
reader, which drops its guard 0.15 s after parrying air, is hit. mk31 fooled the reader most of all generations in the
playable duel, but its feints only pulled back, so it landed fewer hits than gen 12; the mix table now learns with the
punish in place.
The models go to Saved/Training/models_pk (Saved/Training/models is left untouched): pk0..pk31 are copies of mk0..mk31
(the opponent pool), pk32.. are new. A new version that loses clearly to its predecessor is retrained with another seed
(up to 3 attempts), as in the mk chain (boss side: within 15 of 144 against the old version, within 15 of 288 against
the five scripted types).
From pk34 on (argument 'gamecounter') the scripted punisher type is replaced by the playable duel's counter-puncher
(-GameCounter): it guards 90% of the boss's attacks while they last and answers the moment an attack ends (or is cut)
within 230 cm with one of the player's combos. In the game pk33 beat gen 12 clearly against the parry reader but ate
that counter after its single strikes and combo cuts (8.7 hits a round vs gen 12's 0.8); the old punisher never
punished a recovery, so training never saw it.
Argument 'gametempo' (-GameTempo): the boss's attacks play at the game's tempo (wind-up 0.95, first hit no sooner than 0.5 s
after the start): at 1.0 a quick opener hit 0.25 s after it started (0.35 s in the game), so its next attack always beat
the counter in training.
Argument 'gamereader' (-GameReader): the parry reader presses 0.13 s before the hit with a 0.16 s window, as the game's
autopilot reader does (0.05 s and 0.10 s before; gen 36 beat that reader 57 / 57 in training, 12 / 16 in the game).
Argument 'mixcap' (-MixCap=0.4): a mix-up only while the round's mixed share is below 0.4, as the game caps it (duel.MixTarget
0.28 lifted by live learning to ~0.55 against the reader); without it gen 36 mixed nearly every attack in training.
Argument 'mixfloor' (-MixMinShare=0.2): while the round's mixed share is below 0.2, half the mix decisions must mix (the
game's duel.MixMinShare); with the cap alone gen 37 mixed only against the parry reader.
Argument 'gamedefense' (-GameDefense): the counter-puncher and the reader guard through the game's input rules (a guard
cuts a hit reaction past 0.25 s or the own combo between its hit windows; the reader holds its press for 0.45 s and
commits while busy), so the reader is fooled on a combo's later blows as in the game.
Argument 'gameparry' (-GameParry, replaces -ParryCut): an ordinary parry costs posture but leaves the attack running, as
the game's duel.ParryMode 1 does; with -ParryCut a parried boss combo was cut, so its later blows' mix-ups rarely played.
Argument 'liveadapt' (-LiveAdapt): the game's live learning (duel.Adapt 1, kept across rounds per opponent type) judges each
boss attack, move and defense and adds what it learned to the table's values when choosing, and lifts the mix cap from the
game's 0.28 as duel.MixTarget is lifted. In the game a parry reader is beaten by what live learning finds within the bout
(mk31 settles on Attack07 with feints: 31 / 32 won), which tables trained without it could not learn.
Argument 'gamerange' (-GameRange): the game's distance rules for openings - Dodge_Attack_B (jumps back) only within
195 cm, Dodge_Attack_F (dashes ~7 m in) only from 195 cm, a groggy opponent more than 3 m away is approached.
Argument 'gamereach' (-GameReach): the game's reach assist (from 0.35 s before each hit window the boss turns toward the
opponent and slides up to 80 cm) and dash tracking (the SP attacks and Dodge_Attack_F keep facing the opponent until the
dash starts); training's boss turned only between attacks.
Argument 'gamestats' (-GameStats): the game's health and posture per side (boss 7.5 / 15, opponent 4 / 8 as duel.BossStats /
duel.PlayerStats), rounds of up to 45 s and the scripted opponents at the game's power (OppPower 1 instead of 1.8); with 5 HP
each and the opponent at 1.8 the parry reader beat pk48 in 47 of 57 rounds, while in the game the boss wins 27-32 of 32.
Usage: python run_pk.py [count=3] [gamecounter] [gametempo] [gamereader] [mixcap] [mixfloor] [gamedefense] [gameparry] [liveadapt] [gamerange] [gamereach] [gamestats]
"""
import json
import re
import shutil
import subprocess
import sys
import time
import traceback

import selfplay_pool as s

COUNT = int(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1].isdigit() else 3
GAME_COUNTER = "gamecounter" in sys.argv[1:]
GAME_TEMPO = "gametempo" in sys.argv[1:]
GAME_READER = "gamereader" in sys.argv[1:]
MIX_CAP = 0.4 if "mixcap" in sys.argv[1:] else 0.0
MIX_MIN = 0.2 if "mixfloor" in sys.argv[1:] else 0.0
GAME_DEFENSE = "gamedefense" in sys.argv[1:]
GAME_PARRY = "gameparry" in sys.argv[1:]
LIVE_ADAPT = "liveadapt" in sys.argv[1:]
GAME_RANGE = "gamerange" in sys.argv[1:]
GAME_REACH = "gamereach" in sys.argv[1:]
GAME_STATS = "gamestats" in sys.argv[1:]
s.PREFIX, s.SOURCE, s.BASE, s.SP_SCALE, s.RAMP, s.HABIT = "pk", "mk", 31, 1.3, True, True
s.REPEAT_SCALE, s.COMBO_CAP, s.SCRIPTED_SHARE = 0.5, 2.0, 0.6
s.GUARD_BREAK, s.DODGE_PUNISH, s.OPP_POWER, s.TYPED = 3.0, 4.0, 1.8, True
s.OPENING_ROUNDS = s.DEFENSE_ROUNDS = 3600
s.WORKERS, s.MID_EVERY = 4, 600
s.MIX = True
s.READER = True
s.PUNISH = True
s.GAME_COUNTER = GAME_COUNTER
s.GAME_TEMPO = GAME_TEMPO
s.GAME_READER = GAME_READER
s.MIX_CAP = MIX_CAP
s.MIX_MIN = MIX_MIN
s.GAME_DEFENSE = GAME_DEFENSE
s.GAME_PARRY = GAME_PARRY
s.LIVE_ADAPT = LIVE_ADAPT
s.GAME_RANGE = GAME_RANGE
s.GAME_REACH = GAME_REACH
s.GAME_STATS = GAME_STATS
if GAME_STATS:
    s.OPP_POWER = 1.0  # the game's player deals plain damage
SOURCE_MODELS = s.MODELS
s.MODELS = s.TRAINING / "models_pk"
s.LOG = s.TRAINING / "selfplay_pk_log.md"

# Seed the pool: copies of mk0..mk31 (every file of each model), never touching the originals.
s.MODELS.mkdir(exist_ok=True)
for index in range(s.BASE + 1):
    for source in SOURCE_MODELS.glob(f"mk{index}_*"):
        target = s.MODELS / ("pk" + source.name[len(f"mk"):])
        if not target.exists():
            shutil.copy2(source, target)
s.log(f"\n## pk chain started {time.strftime('%Y-%m-%d %H:%M:%S')} (from mk31 + mix punish, 4 workers, 3600 rounds, power 1.8, "
      "typed counters, scripted 0.6, GB3 DP4, patient parry reader, combo mix-ups, boss-side gate"
      + (", punisher = the game's counter-puncher" if GAME_COUNTER else "") + (", game tempo" if GAME_TEMPO else "") + (", game reader" if GAME_READER else "") + (f", mix cap {MIX_CAP}" if MIX_CAP else "") + (f", mix floor {MIX_MIN}" if MIX_MIN else "") + (", game defense" if GAME_DEFENSE else "") + (", game parry" if GAME_PARRY else "") + (", live learning" if LIVE_ADAPT else "") + (", game range" if GAME_RANGE else "") + (", game reach" if GAME_REACH else "") + (", game stats" if GAME_STATS else "") + ")")
scripted_cache = {}


def scripted(version):
    """Boss vs the five scripted types (near_eval, 288 games, punish on): (wins, report text)."""
    if version not in scripted_cache:
        out = subprocess.run([sys.executable, "-B", "near_eval.py", "pk", str(version), "scripted", "0", *(["gamecounter"] if GAME_COUNTER else []), *(["gametempo"] if GAME_TEMPO else []), *(["gamereader"] if GAME_READER else []), *(["mixcap"] if MIX_CAP else []), *(["mixfloor"] if MIX_MIN else []), *(["gamedefense"] if GAME_DEFENSE else []), *(["gameparry"] if GAME_PARRY else []), *(["liveadapt"] if LIVE_ADAPT else []), *(["gamerange"] if GAME_RANGE else []), *(["gamereach"] if GAME_REACH else []), *(["gamestats"] if GAME_STATS else [])],
                             cwd=s.ROOT, capture_output=True, text=True).stdout
        scripted_cache[version] = (int(re.search(r"win (\d+)/", out).group(1)), out)
    return scripted_cache[version]


current = max(s.BASE, max(int(p.name.split("_")[0][2:]) for p in s.MODELS.glob("pk*_opening_q.npy")))
for _ in range(COUNT):
    new = current + 1
    ok = False
    for attempt in range(3):
        try:
            s.SEED_OFFSET = 1000 * attempt
            pool = ",".join(f"pk{i}" for i in range(current + 1))
            s.log(f"- training pk{new} from pk{current} (attempt {attempt + 1}) against pool pk0..pk{current}")
            opening, defense = s.train_step(current, pool)
            s.install(new, opening, defense, s.LAST_MIX)
            mix = json.loads((s.LAST_MIX.parent / "results.json").read_text()).get("mix_choices", {})
            s.log(f"  - pk{new} mix choices (normal/delay/feint): {json.dumps(mix)}")
            result = s.head_to_head(new, current, f"pkeval{new}a{attempt}")
            s.log(f"  - pk{new} vs pk{current} (attempt {attempt + 1}): {json.dumps(result)}")
            boss_new, boss_old = result["as_boss"][0], result["as_opponent"][1]
            ok_boss = boss_new >= boss_old - 15
            s.log(f"  - boss side: pk{new} {boss_new} wins vs pk{current} {boss_old} wins ({'ok' if ok_boss else 'worse'})")
            if ok_boss:
                (sn, _), (so, _) = scripted(new), scripted(current)
                s.log(f"  - vs scripted: pk{new} {sn}/288 vs pk{current} {so}/288 ({'ok' if sn >= so - 15 else 'worse'})")
                if sn >= so - 15:
                    ok = True
                    break
                scripted_cache.pop(new, None)
            s.log(f"  - pk{new} clearly worse than pk{current}: discarded")
            for p in s.MODELS.glob(f"pk{new}_*"):
                p.unlink()
        except Exception:
            s.log(f"!! pk{new} attempt {attempt + 1} failed: {traceback.format_exc()[-500:]}")
    if not ok:
        s.log(f"!! pk{new}: all attempts were worse or failed; stopping")
        break
    s.log(f"  - pk{new} vs pk31 (= mk31): {json.dumps(s.head_to_head(new, 31, f'pkeval{new}x'))}")
    s.log(f"  - pk{new} distribution vs scripted: " + scripted(new)[1].replace("\n", " | "))
    current = new
s.log(f"## pk chain finished {time.strftime('%Y-%m-%d %H:%M:%S')}")
