"""Pool self-play: pv(k+1) = pv(k) trained against a random draw from pv0..pv(k) each round (pv0..pv5 = v0..v5).

Each step trains the opening table, then the defense table, against a frozen table-driven opponent, and then
evaluates the new version head to head against its predecessor (and against v0) in both seats.

Usage: python selfplay.py [last_version]   (default 5; needs models/v0_* and models/v1_* in place)
"""
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

import numpy as np

ROOT = Path(r"E:\EL")
TRAINING = ROOT / "RL_UNREAL" / "Saved" / "Training"
MODELS = TRAINING / "models"
PROJECT = ROOT / "RL_UNREAL" / "Saved" / "HeadlessSmoke" / "ParryVerification" / "RL_UNREAL.uproject"
ENGINE = Path(r"E:\Relocated\Engines\Epic\UE_5.7")
UNREAL = ENGINE / "Engine" / "Binaries" / "Win64" / "UnrealEditor-Cmd.exe"
LOG = TRAINING / "selfplay_pool_log.md"

PREFIX = "pv"   # model name prefix of this chain
SOURCE = None   # prefix whose models 0..BASE seed this chain (None: v0..v5 of the first chain)
REPEAT_SCALE = 0.0  # -RepeatRead: same attack group twice in a row deals this factor (0: off); state carries the group
GUARD_BREAK = 0.0  # -GuardBreak: SPAttack guarded hits cost x times the posture
DODGE_PUNISH = 0.0  # -DodgePunish: dodged attacker loses x posture (combos), x/2 (singles)
HARD = False  # -HardOpponents: scripted archetypes become extreme (turtle almost always guards, dodger almost always dodges)
SCRIPTED_SHARE = 0.0  # -OppScriptedShare: fraction of training rounds against the scripted archetypes instead of pool tables
OPP_POWER = 0.0  # -OppPower: scripted archetypes deal x times the damage
TYPED = False  # -TypedCounter: fast type-specific counters, twice-as-fast aggressor
COMBO_CAP = 0.0  # -ComboTotalCap: hit scales of a multi-hit montage sum to at most this (0: off)
HABIT = False  # -OpponentHabit: opening state carries what the opponent did against recent attacks
DIVERSITY = 0.0  # learner --diversity-bonus for opening training
DUEL_HP = 0.0  # -DuelHP for every game (0: blueprint default 5)
RAMP = False  # -ComboRamp: combo hits deal 0.6, 0.7, 0.8, 0.9, 1.0
COMBO_SCALE = 1.0  # -ComboDamageScale for every game of this chain
SP_SCALE = 1.0  # -SingleDamageScale for every game of this chain
BASE = 5  # existing v0..v5 form the starting pool; v5 was trained under the evaluation conditions
ALPHA_START, ALPHA_FINAL = 0.08, 0.02  # learner learning rate schedule
SEED_OFFSET = 0  # added to the training seeds (retries after a bad version use another one)
OPENING_ROUNDS = 3000
DEFENSE_ROUNDS = 3000
MID_EVERY = 500
EVAL_ROUNDS = 144
WORKERS = 4  # parallel Unreal instances per training run (must divide the round counts)
MIX = False  # -MixDecisions: the boss learns a mix-up table (normal / delay / feint of the first blow) with the opening table
LAST_MIX = None  # mix table trained by the last train_step (MIX only)
GAME_PARRY = False  # -GameParry: an ordinary parry leaves the attack running (the game's duel.ParryMode 1) instead of -ParryCut
GAME_STATS = False  # -GameStats: the game's health / posture per side (boss 7.5 / 15, opponent 4 / 8) and 45 s rounds
GAME_REACH = False  # -GameReach: the game's reach assist (turn + slide up to 80 cm before each hit) and dash tracking
GAME_RANGE = False  # -GameRange: the game's distance rules (Dodge_Attack_B within 195 cm, Dodge_Attack_F from 195 cm, chase a far groggy opponent)
LIVE_ADAPT = False  # -LiveAdapt: the game's live learning (duel.Adapt, AdaptKeep) judges the boss's moves and adds to the table's values
GAME_DEFENSE = False  # -GameDefense: the counter-puncher and reader guard through the game's input rules (hit escape, combo cancel, held press)
MIX_MIN = 0.0  # -MixMinShare=<x>: below that mixed share half the mix decisions must mix (the game's duel.MixMinShare)
MIX_CAP = 0.0  # -MixCap=<x>: a mix-up only while the round's mixed share is below x (the game's duel.MixTarget)
GAME_READER = False  # -GameReader: the parry reader presses 0.13 s early with a 0.16 s window, like the game's autopilot reader
GAME_TEMPO = False  # -GameTempo: the boss's attacks follow the playable duel's tempo (wind-up 0.95, first hit >= 0.5 s after the start)
GAME_COUNTER = False  # -GameCounter: the scripted punisher fights like the game's counter-puncher autopilot (guards 90%, answers an attack's end with a player combo)
PUNISH = False  # -MixPunish: a defense press during the boss's delay / feint hold is answered by a strike once its parry window ran out
READER = False  # -ParryReader: fifth scripted archetype that parries every blow at its normal tempo (whiffs on delays / feints)

sys.path.insert(0, str(ROOT))
from export_tables import main as export_tables, expand_defense, expand_opening  # noqa: E402

_port = [9300]
_ROUND = re.compile(r"Duel round=(\d+) result=(\d) boss=([\d.]+) opponent=([\d.]+)")


def log(text):
    print(text, flush=True)
    with open(LOG, "a", encoding="utf-8") as handle:
        handle.write(text + "\n")


def next_port(count=1):
    """First of `count` consecutive free ports."""
    import socket
    while True:
        base = _port[0] + 1
        _port[0] += count
        free = True
        for port in range(base, base + count):
            with socket.socket() as probe:
                free = free and probe.connect_ex(("127.0.0.1", port)) != 0
        if free:
            return base


def unreal_args(name, port, split_train, opp, mid_every=0, mid_rounds=0, worker=0, workers=1, mix=False):
    # With several workers each instance plays 1/workers of every round block, on interleaved scenario seeds.
    log_name = name if workers == 1 else f"{name}-w{worker}"
    mid_every, mid_rounds = mid_every // workers, mid_rounds // workers
    args = [str(UNREAL), str(PROJECT), "/Game/CombatSandbox/Lvl_BossDuel", "-game", f"-BossLockstepPort={port + worker}",
            f"-SplitEval={EVAL_ROUNDS // workers}", f"-SplitTrain={split_train // workers}",
            f"-ScenarioStride={workers}", f"-ScenarioOffset={worker}",
            f"-OppPoolDir={MODELS}", f"-OppPool={opp}",
            f"-SingleDamageScale={SP_SCALE}", f"-ComboDamageScale={COMBO_SCALE}", *(["-ComboRamp"] if RAMP else []), *([f"-DuelHP={DUEL_HP}"] if DUEL_HP else []), *(["-OpponentHabit"] if HABIT else []), *(["-RepeatRead", f"-RepeatScale={REPEAT_SCALE}"] if REPEAT_SCALE else []), *([f"-ComboTotalCap={COMBO_CAP}"] if COMBO_CAP else []), *([f"-OppScriptedShare={SCRIPTED_SHARE}"] if SCRIPTED_SHARE and split_train > 1 else []), *(["-HardOpponents"] if HARD else []), *([f"-OppPower={OPP_POWER}"] if OPP_POWER else []), *(["-TypedCounter"] if TYPED else []),*([f"-GuardBreak={GUARD_BREAK}"] if GUARD_BREAK else []), *([f"-DodgePunish={DODGE_PUNISH}"] if DODGE_PUNISH else []), "-OpponentArchetypes", "-ParryCut", "-ChainDecisions", "-OpponentCue", "-OppEpsilon=0.15",
            *(["-MixDecisions"] if mix else []), *(["-ParryReader"] if READER else []), *(["-MixPunish"] if PUNISH else []), *(["-GameCounter"] if GAME_COUNTER else []), *(["-GameTempo"] if GAME_TEMPO else []), *(["-GameReader"] if GAME_READER else []), *([f"-MixCap={MIX_CAP}"] if MIX_CAP else []), *([f"-MixMinShare={MIX_MIN}"] if MIX_MIN else []), *(["-GameDefense"] if GAME_DEFENSE else []), *(["-GameParry"] if GAME_PARRY else []), *(["-GameRange"] if GAME_RANGE else []), *(["-GameReach"] if GAME_REACH else []), *(["-GameStats"] if GAME_STATS else []), *(["-LiveAdapt"] if LIVE_ADAPT else []), "-DefenseStateV2", "-DefenseReaction=0.15", "-nullrhi", "-UseFixedTimeStep", "-FPS=60", "-nosound",
            "-unattended", "-NoCrashDialog", "-ddc=InstalledNoZenLocalFallback",
            f"-UserDir={PROJECT.parent}", f"-abslog={TRAINING / ('Unreal-' + log_name + '.log')}"]
    if mid_every:
        args += [f"-MidEvalEvery={mid_every}", f"-MidEvalRounds={mid_rounds}"]
    return args


def run_multi(name, learner_args, games):
    """One learner (serving several ports) and one Unreal per entry of `games`; returns (learner, [games])."""
    learner, first = run_pair(name, learner_args, games[0], None)
    env = dict(os.environ, PYTHONPATH=str(TRAINING / "python"), TEMP=str(TRAINING), TMP=str(TRAINING))
    env["UE-LocalDataCachePath"] = str(PROJECT.parent / ".." / "DDC")
    others = [subprocess.Popen(game, cwd=PROJECT.parent, env=env, creationflags=subprocess.CREATE_NO_WINDOW)
              for game in games[1:]]
    return learner, [first, *others]


def run_pair(name, learner_args, unreal, port):
    env = dict(os.environ, PYTHONPATH=str(TRAINING / "python"), TEMP=str(TRAINING), TMP=str(TRAINING))
    env["UE-LocalDataCachePath"] = str(PROJECT.parent / ".." / "DDC")
    out = open(TRAINING / f"{name}.out.log", "w")
    err = open(TRAINING / f"{name}.err.log", "w")
    flags = subprocess.CREATE_NO_WINDOW
    learner = subprocess.Popen([sys.executable, "-B", str(ROOT / "train_unreal_duel.py"), *map(str, learner_args)],
                               cwd=ROOT, env=env, stdout=out, stderr=err, creationflags=flags)
    time.sleep(3)
    if learner.poll() is not None:
        raise RuntimeError(f"learner {name} failed: {(TRAINING / (name + '.err.log')).read_text(errors='replace')[-400:]}")
    game = subprocess.Popen(unreal, cwd=PROJECT.parent, env=env, creationflags=flags)
    return learner, game


def finish(pairs):
    for learner, game in pairs:
        learner.wait()
        for process in (game if isinstance(game, list) else [game]):
            try:
                process.wait(timeout=120)
            except subprocess.TimeoutExpired:
                process.kill()


def latest(name):
    return sorted((TRAINING / "runs").glob(f"duel-{name}-*"))[-1]


def train_step(version, opponent):
    # opponent: comma-separated pool names, e.g. "pv0,pv1"
    """Return (opening, defense) paths of version+1 trained from `version` against `opponent`."""
    stamp = time.strftime("%Y%m%d-%H%M%S")
    cur_open = MODELS / f"{PREFIX}{version}_opening_q.npy"
    cur_def = MODELS / f"{PREFIX}{version}_defense_q.npy"
    seed = 100 + version + SEED_OFFSET
    global LAST_MIX
    cur_mix = MODELS / f"{PREFIX}{version}_mix_q.npy"
    if MIX and not cur_mix.exists():
        # versions trained without mix-ups start from an empty mix table (every choice unvisited)
        cur_mix = TRAINING / "mix_zero.npy"
        np.save(cur_mix, np.zeros((4, 4, 3, 8, 3), dtype=np.float32))
    mix_args = ["--mix", cur_mix] if MIX else []
    # 1. opening table
    name = f"pp-{PREFIX}{version + 1}-open"
    port = next_port(WORKERS)
    run = TRAINING / "runs" / f"duel-{name}-{stamp}"
    learner = [run, cur_def, "--opening", cur_open, "--rounds", OPENING_ROUNDS, "--eval-rounds", EVAL_ROUNDS,
               "--mid-every", MID_EVERY, "--mid-rounds", EVAL_ROUNDS, "--collapse-share", 1.01,
               "--alpha-start", ALPHA_START, "--alpha-final", ALPHA_FINAL, "--epsilon-start", 0.25, "--optimistic", 0.15, "--seed", seed, "--port", port, "--workers", WORKERS,
               "--diversity-bonus", DIVERSITY, *mix_args]
    finish([run_multi(name, learner, [unreal_args(name, port, OPENING_ROUNDS, opponent, MID_EVERY, EVAL_ROUNDS, i, WORKERS, MIX)
                                      for i in range(WORKERS)])])
    new_open = run / "opening_q.npy"
    LAST_MIX = run / "mix_q.npy" if MIX else None
    mix_args = ["--mix", LAST_MIX] if MIX else []
    # 2. defense table, against the same opponent, with the new opening table fixed
    name = f"pp-{PREFIX}{version + 1}-def"
    port = next_port(WORKERS)
    run2 = TRAINING / "runs" / f"duel-{name}-{stamp}"
    learner = [run2, cur_def, "--opening", new_open, "--train-defense", "--rounds", DEFENSE_ROUNDS,
               "--eval-rounds", EVAL_ROUNDS, "--mid-every", MID_EVERY, "--mid-rounds", EVAL_ROUNDS,
               "--collapse-share", 1.01, "--alpha-start", ALPHA_START, "--alpha-final", ALPHA_FINAL, "--epsilon-start", 0.25, "--optimistic", 0.15,
               "--seed", seed + 50, "--port", port, "--workers", WORKERS, *mix_args]
    finish([run_multi(name, learner, [unreal_args(name, port, DEFENSE_ROUNDS, opponent, MID_EVERY, EVAL_ROUNDS, i, WORKERS, MIX)
                                      for i in range(WORKERS)])])
    new_def = run2 / "defense_q.npy"
    return new_open, new_def


def install(version, opening, defense, mix=None):
    if mix is not None:
        q_mix = np.load(mix).astype(np.float32)
        np.save(MODELS / f"{PREFIX}{version}_mix_q.npy", q_mix)
        q_mix.tofile(MODELS / f"{PREFIX}{version}_mix.bin")
    np.save(MODELS / f"{PREFIX}{version}_opening_q.npy", expand_opening(np.load(opening)))
    np.save(MODELS / f"{PREFIX}{version}_defense_q.npy", expand_defense(np.load(defense)))
    export_tables(str(MODELS / f"{PREFIX}{version}_opening_q.npy"), str(MODELS / f"{PREFIX}{version}_defense_q.npy"),
                  str(MODELS / f"{PREFIX}{version}"))


def match(boss, opp, tag):
    """Boss version plays greedily against table opponent `opp`; returns rows of (result, bossHP, oppHP)."""
    name = f"pp-{tag}-{PREFIX}{boss}-vs-{PREFIX}{opp}"
    stamp = time.strftime("%Y%m%d-%H%M%S")
    port = next_port()
    (TRAINING / f"Unreal-{name}.log").unlink(missing_ok=True)
    run = TRAINING / "runs" / f"duel-{name}-{stamp}"
    mix = MODELS / f"{PREFIX}{boss}_mix_q.npy"
    mix = MIX and mix.exists()  # versions without a trained mix table play every first blow normally
    learner = [run, MODELS / f"{PREFIX}{boss}_defense_q.npy", "--play", MODELS / f"{PREFIX}{boss}_opening_q.npy",
               "--eval-rounds", EVAL_ROUNDS, "--port", port, *(["--mix", MODELS / f"{PREFIX}{boss}_mix_q.npy"] if mix else [])]
    return name, run_pair(name, learner, unreal_args(name, port, 1, f"{PREFIX}{opp}", mix=mix), port)


def read_match(name):
    text = (TRAINING / f"Unreal-{name}.log").read_text(encoding="utf-8", errors="ignore")
    return [(int(m.group(2)), float(m.group(3)), float(m.group(4))) for m in _ROUND.finditer(text)][:EVAL_ROUNDS]


def head_to_head(new, old, tag):
    first = match(new, old, tag + "a")          # new as boss
    second = match(old, new, tag + "b")         # new as opponent
    finish([first[1], second[1]])
    a, b = read_match(first[0]), read_match(second[0])
    new_wins = sum(r[0] == 1 for r in a) + sum(r[0] == 0 for r in b)
    old_wins = sum(r[0] == 0 for r in a) + sum(r[0] == 1 for r in b)
    n = len(a) + len(b)
    return {"new": new, "old": old, "games": n, "new_wins": new_wins, "old_wins": old_wins,
            "draws": n - new_wins - old_wins,
            "as_boss": [sum(r[0] == 1 for r in a), sum(r[0] == 0 for r in a), len(a)],
            "as_opponent": [sum(r[0] == 0 for r in b), sum(r[0] == 1 for r in b), len(b)]}


def prepare_base():
    """Seed this chain: <PREFIX>0..BASE from SOURCE (or v0..v5), defense tables expanded to the current layout."""
    for index in range(BASE + 1):
        if not (MODELS / f"{PREFIX}{index}_opening.bin").exists():
            src = SOURCE or "v"
            install(index, MODELS / f"{src}{index}_opening_q.npy", MODELS / f"{src}{index}_defense_q.npy")


def main(last):
    P = PREFIX
    log(f"\n## pool self-play {P} started {time.strftime('%Y-%m-%d %H:%M:%S')} (up to {P}{last}, SP scale {SP_SCALE}, combo scale {COMBO_SCALE}, ramp {RAMP}, HP {DUEL_HP}, diversity {DIVERSITY}, habit {HABIT})")
    prepare_base()
    for version in range(BASE, last):
        pool = ",".join(f"{P}{i}" for i in range(version + 1))
        if (MODELS / f"{P}{version + 1}_opening_q.npy").exists():
            log(f"- {P}{version + 1} already trained, skipping training")
        else:
            log(f"- training {P}{version + 1} from {P}{version} against pool {pool}")
            opening, defense = train_step(version, pool)
            install(version + 1, opening, defense)
        done = LOG.read_text(encoding="utf-8")
        for old in sorted({version, version - 1, 0}):
            if f"{P}{version + 1} vs {P}{old}:" in done:
                continue
            result = head_to_head(version + 1, old, f"eval{version + 1}")
            log(f"  - {P}{version + 1} vs {P}{old}: {json.dumps(result)}")
    # final round robin of the last version against every earlier one
    done = LOG.read_text(encoding="utf-8")
    for old in range(1, last):
        if f"{P}{last} vs {P}{old}:" not in done:
            log(f"  - {P}{last} vs {P}{old}: {json.dumps(head_to_head(last, old, f'final{last}'))}")
    log(f"## pool self-play {P} finished {time.strftime('%Y-%m-%d %H:%M:%S')}")


if __name__ == "__main__":
    # usage: selfplay_pool.py [last] [base] [prefix] [source_prefix] [sp_scale]
    argv = sys.argv[1:]
    last = int(argv[0]) if len(argv) > 0 else 8
    if len(argv) > 1:
        BASE = int(argv[1])
    if len(argv) > 2:
        PREFIX = argv[2]
        LOG = TRAINING / f"selfplay_{PREFIX}_log.md"
    if len(argv) > 3:
        SOURCE = argv[3]
    if len(argv) > 4:
        SP_SCALE = float(argv[4])
    if len(argv) > 5:
        COMBO_SCALE = float(argv[5])
    if len(argv) > 6:
        RAMP = argv[6] == "ramp"
    if len(argv) > 7:
        DUEL_HP = float(argv[7])
    if len(argv) > 8:
        DIVERSITY = float(argv[8])
    if len(argv) > 9:
        HABIT = argv[9] == "habit"
    if len(argv) > 10:
        REPEAT_SCALE = float(argv[10])
    if len(argv) > 11:
        COMBO_CAP = float(argv[11])
    if len(argv) > 12:
        SCRIPTED_SHARE = float(argv[12])
    main(last)
