"""Evaluate a version as boss with near-best sampling (--near-delta), against the pool or against scripted archetypes.

Usage: python near_eval.py <prefix> <version> <pool_size|scripted> <delta> [delta ...]
pool_size: boss vs table opponents prefix0..prefix{n-1}; 'scripted': boss vs the four scripted archetypes
(no table opponent), which is where per-archetype differentiation can be measured.
"""
import collections
import math
import re
import sys
import time

import selfplay_pool as s

PUNISH_ARG = "punish" in sys.argv[4:]  # trailing "punish": evaluate any chain's model with the -MixPunish boss reflex
GAME_COUNTER_ARG = "gamecounter" in sys.argv[4:]  # trailing "gamecounter": the punisher type plays as the game's counter-puncher
GAME_TEMPO_ARG = "gametempo" in sys.argv[4:]  # trailing "gametempo": the boss's attacks follow the game's tempo
GAME_READER_ARG = "gamereader" in sys.argv[4:]  # trailing "gamereader": the parry reader times its press like the game's
MIX_CAP_ARG = "mixcap" in sys.argv[4:]  # trailing "mixcap": mix-ups only while the round's mixed share is below 0.4
MIX_FLOOR_ARG = "mixfloor" in sys.argv[4:]  # trailing "mixfloor": below a 0.2 mixed share half the decisions must mix
GAME_DEFENSE_ARG = "gamedefense" in sys.argv[4:]  # trailing "gamedefense": counter-puncher / reader guard by the game's input rules
GAME_PARRY_ARG = "gameparry" in sys.argv[4:]  # trailing "gameparry": a parry leaves the attack running, as in the game
GAME_STATS_ARG = "gamestats" in sys.argv[4:]  # trailing "gamestats": the game's health / posture, 45 s rounds, opponent power 1
GAME_REACH_ARG = "gamereach" in sys.argv[4:]  # trailing "gamereach": the game's reach assist and dash tracking
GAME_RANGE_ARG = "gamerange" in sys.argv[4:]  # trailing "gamerange": the game's distance rules for openings
LIVE_ADAPT_ARG = "liveadapt" in sys.argv[4:]  # trailing "liveadapt": the game's live learning adds to the table's values
sys.argv[4:] = [a for a in sys.argv[4:] if a not in ("punish", "gamecounter", "gametempo", "gamereader", "mixcap", "mixfloor", "gamedefense", "gameparry", "liveadapt", "gamerange", "gamereach", "gamestats")]
prefix, version, mode = sys.argv[1], int(sys.argv[2]), sys.argv[3]
deltas = [float(t) for t in sys.argv[4:]]
s.PREFIX, s.SP_SCALE, s.RAMP, s.HABIT = prefix, 1.3, True, True
s._port[0] = 9800  # keep clear of the training run ports
s.REPEAT_SCALE, s.COMBO_CAP = {"rk": (0.7, 3.0), "sk": (0.5, 2.0), "tk": (0.5, 2.0), "uk": (0.5, 2.0), "vk": (0.5, 2.0), "wk": (0.5, 2.0), "xk": (0.5, 2.0), "mk": (0.5, 2.0), "pk": (0.5, 2.0)}.get(prefix, (0.0, 0.0))
if prefix in ("mk", "pk"):
    s.READER = True  # the mk chain trains against the parry reader
if PUNISH_ARG:
    s.PUNISH = True
if GAME_COUNTER_ARG:
    s.GAME_COUNTER = True
if GAME_TEMPO_ARG:
    s.GAME_TEMPO = True
if GAME_READER_ARG:
    s.GAME_READER = True
if MIX_CAP_ARG:
    s.MIX_CAP = 0.4
if MIX_FLOOR_ARG:
    s.MIX_MIN = 0.2
if GAME_DEFENSE_ARG:
    s.GAME_DEFENSE = True
if GAME_PARRY_ARG:
    s.GAME_PARRY = True
if GAME_RANGE_ARG:
    s.GAME_RANGE = True
if GAME_REACH_ARG:
    s.GAME_REACH = True
if LIVE_ADAPT_ARG:
    s.LIVE_ADAPT = True
if prefix == "pk":
    s.PUNISH = True  # pk chain: the boss punishes a press during its delay / feint hold (models in models_pk)
    s.MODELS = s.TRAINING / "models_pk"
if prefix in ("xk", "mk", "pk"):
    s.GUARD_BREAK, s.DODGE_PUNISH, s.OPP_POWER, s.TYPED = 3.0, 4.0, 1.8, True
if prefix == "uk":
    s.GUARD_BREAK, s.DODGE_PUNISH = 3.0, 4.0
if prefix == "wk":
    s.GUARD_BREAK, s.DODGE_PUNISH = 3.0, 4.0
if prefix == "vk":
    s.GUARD_BREAK, s.DODGE_PUNISH = 5.0, 8.0
if GAME_STATS_ARG:
    s.GAME_STATS, s.OPP_POWER = True, 1.0  # the game's player deals plain damage
if mode == "scripted":
    s.EVAL_ROUNDS = 288  # more games: per-type shares are noisy at 144
ARCH = ("aggressor", "turtle", "dodger", "punisher", "reader")[:5 if s.READER else 4]
for d in deltas:
    name = f"pp-near{d}-{mode}-{prefix}{version}" + ("-live" if s.LIVE_ADAPT else "") + ("-range" if s.GAME_RANGE else "") + ("-reach" if s.GAME_REACH else "") + ("-stats" if s.GAME_STATS else "")
    port = s.next_port()
    run = s.TRAINING / "runs" / f"duel-{name}-{time.strftime('%Y%m%d-%H%M%S')}"
    learner = [run, s.MODELS / f"{prefix}{version}_defense_q.npy", "--play", s.MODELS / f"{prefix}{version}_opening_q.npy",
               "--eval-rounds", s.EVAL_ROUNDS, "--port", port, "--near-delta", d]
    mix = s.MODELS / f"{prefix}{version}_mix_q.npy"
    if mix.exists():  # chains with mix-ups (mk): the boss plays its trained mix table
        learner += ["--mix", mix]
    (s.TRAINING / f"Unreal-{name}.log").unlink(missing_ok=True)
    pool = ",".join(f"{prefix}{i}" for i in range(int(mode))) if mode != "scripted" else prefix + "0"
    args = s.unreal_args(name, port, 1, pool, mix=mix.exists())
    if mode == "scripted":
        args = [a for a in args if not a.startswith(("-OppOpeningTable", "-OppDefenseTable", "-OppPool", "-OppEpsilon"))]
    s.finish([s.run_pair(name, learner, args, port)])
    text = (s.TRAINING / f"Unreal-{name}.log").read_text(encoding="utf-8", errors="ignore")
    results = [int(m) for m in re.findall(r"Duel round=\d+ result=(\d)", text)][:s.EVAL_ROUNDS]
    wins, losses = results.count(1), results.count(0)
    rows = [(int(a), int(x)) for a, x in re.findall(r"BossAction round=\d+ archetype=(\d) kind=0 action=(\d+)", text) if int(x) >= 5]
    tot = collections.Counter(x for _, x in rows)
    n = sum(tot.values())
    ent = lambda c: -sum(v / sum(c.values()) * math.log(v / sum(c.values())) for v in c.values()) / math.log(18) if c else 0
    dists = [{x: collections.Counter(y for a, y in rows if a == k)[x] / max(1, sum(1 for a, _ in rows if a == k)) for x in range(5, 23)} for k in range(len(ARCH))]
    pairs = [0.5 * sum(abs(p[x] - q[x]) for x in p) for i, p in enumerate(dists) for q in dists[i + 1:]]
    top = ", ".join(f"{a}:{c / n:.0%}" for a, c in tot.most_common(5)) if n else "-"
    print(f"delta={d:<5} {mode} win {wins}/{len(results)} loss {losses} draw {len(results) - wins - losses} entropy {ent(tot):.2f} "
          f"diff {sum(pairs) / len(pairs):.2f} top {top}", flush=True)
    mixes = [(int(a), int(x)) for a, x in re.findall(r"BossAction round=\d+ archetype=(\d) kind=3 action=(\d+)", text)]
    if mixes:
        print("    mix " + " ".join(f"{ARCH[k]}:" + "/".join(str(sum(1 for a, x in mixes if a == k and x == m)) for m in range(3))
                                   for k in range(len(ARCH))) + " (normal/delay/feint)", flush=True)
    if mode == "scripted":  # wins per archetype (round -> archetype from the boss's action lines)
        arch = {int(r): int(a) for r, a in re.findall(r"BossAction round=(\d+) archetype=(\d)", text)}
        res = {int(r): int(x) for r, x in re.findall(r"Duel round=(\d+) result=(\d)", text)}
        print("    wins " + " ".join(f"{ARCH[k]}:{sum(1 for r, x in res.items() if arch.get(r) == k and x == 1)}/"
                                    f"{sum(1 for r in res if arch.get(r) == k)}" for k in range(len(ARCH))), flush=True)
    for k in range(len(ARCH)):
        per = collections.Counter(x for a, x in rows if a == k)
        if per:
            print(f"    {ARCH[k]:<9} n={sum(per.values())} " + ", ".join(f"{a}:{c / sum(per.values()):.0%}" for a, c in per.most_common(3)), flush=True)
