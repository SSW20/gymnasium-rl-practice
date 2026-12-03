"""Iterated self-play for the duel boss: v(k+1) = v(k) trained against v(k-1), up to a final version.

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
LOG = TRAINING / "selfplay_log_noFirst.md"

OPENING_ROUNDS = 1500
DEFENSE_ROUNDS = 1500
MID_EVERY = 500
EVAL_ROUNDS = 144

sys.path.insert(0, str(ROOT))
from export_tables import main as export_tables  # noqa: E402

_port = [9100]
_ROUND = re.compile(r"Duel round=(\d+) result=(\d) boss=([\d.]+) opponent=([\d.]+)")


def log(text):
    print(text, flush=True)
    with open(LOG, "a", encoding="utf-8") as handle:
        handle.write(text + "\n")


def next_port():
    import socket
    while True:
        _port[0] += 1
        with socket.socket() as probe:
            if probe.connect_ex(("127.0.0.1", _port[0])) != 0:
                return _port[0]


def unreal_args(name, port, split_train, opp, mid_every=0, mid_rounds=0):
    args = [str(UNREAL), str(PROJECT), "/Game/CombatSandbox/Lvl_BossDuel", "-game", f"-BossLockstepPort={port}",
            f"-SplitEval={EVAL_ROUNDS}", f"-SplitTrain={split_train}",
            f"-OppOpeningTable={MODELS / (opp + '_opening.bin')}", f"-OppDefenseTable={MODELS / (opp + '_defense.bin')}",
            "-OpponentArchetypes", "-ParryCut", "-ChainDecisions", "-OpponentCue", "-OppEpsilon=0.15",
            "-DefenseStateV2", "-DefenseReaction=0.15", "-nullrhi", "-UseFixedTimeStep", "-FPS=60", "-nosound",
            "-unattended", "-NoCrashDialog", "-ddc=InstalledNoZenLocalFallback",
            f"-UserDir={PROJECT.parent}", f"-abslog={TRAINING / ('Unreal-' + name + '.log')}"]
    if mid_every:
        args += [f"-MidEvalEvery={mid_every}", f"-MidEvalRounds={mid_rounds}"]
    return args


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
        try:
            game.wait(timeout=120)
        except subprocess.TimeoutExpired:
            game.kill()


def latest(name):
    return sorted((TRAINING / "runs").glob(f"duel-{name}-*"))[-1]


def train_step(version, opponent):
    """Return (opening, defense) paths of version+1 trained from `version` against `opponent`."""
    stamp = time.strftime("%Y%m%d-%H%M%S")
    cur_open = MODELS / f"v{version}_opening_q.npy"
    cur_def = MODELS / f"v{version}_defense_q.npy"
    seed = 100 + version
    # 1. opening table
    name = f"sp-v{version + 1}-open"
    port = next_port()
    run = TRAINING / "runs" / f"duel-{name}-{stamp}"
    learner = [run, cur_def, "--opening", cur_open, "--rounds", OPENING_ROUNDS, "--eval-rounds", EVAL_ROUNDS,
               "--mid-every", MID_EVERY, "--mid-rounds", EVAL_ROUNDS, "--collapse-share", 1.01,
               "--alpha-start", 0.08, "--alpha-final", 0.02, "--epsilon-start", 0.25, "--seed", seed, "--port", port]
    finish([run_pair(name, learner, unreal_args(name, port, OPENING_ROUNDS, opponent, MID_EVERY, EVAL_ROUNDS), port)])
    new_open = run / "opening_q.npy"
    # 2. defense table, against the same opponent, with the new opening table fixed
    name = f"sp-v{version + 1}-def"
    port = next_port()
    run2 = TRAINING / "runs" / f"duel-{name}-{stamp}"
    learner = [run2, cur_def, "--opening", new_open, "--train-defense", "--rounds", DEFENSE_ROUNDS,
               "--eval-rounds", EVAL_ROUNDS, "--mid-every", MID_EVERY, "--mid-rounds", EVAL_ROUNDS,
               "--collapse-share", 1.01, "--alpha-start", 0.08, "--alpha-final", 0.02, "--epsilon-start", 0.3,
               "--seed", seed + 50, "--port", port]
    finish([run_pair(name, learner, unreal_args(name, port, DEFENSE_ROUNDS, opponent, MID_EVERY, EVAL_ROUNDS), port)])
    new_def = run2 / "defense_q.npy"
    return new_open, new_def


def install(version, opening, defense):
    np.save(MODELS / f"v{version}_opening_q.npy", np.load(opening))
    np.save(MODELS / f"v{version}_defense_q.npy", np.load(defense))
    export_tables(str(MODELS / f"v{version}_opening_q.npy"), str(MODELS / f"v{version}_defense_q.npy"),
                  str(MODELS / f"v{version}"))


def match(boss, opp, tag):
    """Boss version plays greedily against table opponent `opp`; returns rows of (result, bossHP, oppHP)."""
    name = f"sp-{tag}-v{boss}-vs-v{opp}"
    stamp = time.strftime("%Y%m%d-%H%M%S")
    port = next_port()
    (TRAINING / f"Unreal-{name}.log").unlink(missing_ok=True)
    run = TRAINING / "runs" / f"duel-{name}-{stamp}"
    learner = [run, MODELS / f"v{boss}_defense_q.npy", "--play", MODELS / f"v{boss}_opening_q.npy",
               "--eval-rounds", EVAL_ROUNDS, "--port", port]
    return name, run_pair(name, learner, unreal_args(name, port, 1, f"v{opp}"), port)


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


def main(last):
    log(f"\n## self-play started {time.strftime('%Y-%m-%d %H:%M:%S')} (up to v{last})")
    for version in range(1, last):
        opponent = f"v{version - 1}"
        if (MODELS / f"v{version + 1}_opening_q.npy").exists():
            log(f"- v{version + 1} already trained, skipping training")
        else:
            log(f"- training v{version + 1} from v{version} against {opponent}")
            opening, defense = train_step(version, opponent)
            install(version + 1, opening, defense)
        done = LOG.read_text(encoding="utf-8")
        for old in sorted({version, 0}):
            if f"v{version + 1} vs v{old}:" in done:
                continue
            result = head_to_head(version + 1, old, f"eval{version + 1}")
            log(f"  - v{version + 1} vs v{old}: {json.dumps(result)}")
    log(f"## self-play finished {time.strftime('%Y-%m-%d %H:%M:%S')}")


if __name__ == "__main__":
    main(int(sys.argv[1]) if len(sys.argv) > 1 else 5)
