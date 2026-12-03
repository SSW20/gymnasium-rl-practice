"""Unattended run: extend the dw chain (no diversity bonus), then pick the best boss and write a report.

Usage: python overnight.py <T> [last_version=15]
T is the softmax temperature chosen from the temperature sweep (applied to opening decisions at evaluation).
Existing models are never overwritten; the chosen model is copied to models/best_*.
"""
import collections
import json
import math
import re
import shutil
import subprocess
import sys
import time
import traceback

import numpy as np

import selfplay_pool as s

T_STAR = float(sys.argv[1])
LAST = int(sys.argv[2]) if len(sys.argv) > 2 else 15
PREFIX, FIRST, POOL_SIZE = "fv", 10, 11     # candidates fv10..fvLAST (fv0..fv10 = dw0..dw10 copies), benchmark pool fv0..fv10
REPORT = s.ROOT / "OVERNIGHT_REPORT.md"
out = s.TRAINING / "overnight_results.json"
s.PREFIX, s.SP_SCALE, s.RAMP, s.SOURCE, s.BASE, s.HABIT = PREFIX, 1.3, True, "dw", FIRST, True
s.LOG = s.TRAINING / "selfplay_fv_log.md"


def say(text):
    print(time.strftime("%H:%M:%S"), text, flush=True)


def evaluate(version, T, pool):
    name = f"pp-night-{PREFIX}{version}-T{T}"
    port = s.next_port()
    run = s.TRAINING / "runs" / f"duel-{name}-{time.strftime('%Y%m%d-%H%M%S')}"
    learner = [run, s.MODELS / f"{PREFIX}{version}_defense_q.npy", "--play", s.MODELS / f"{PREFIX}{version}_opening_q.npy",
               "--eval-rounds", s.EVAL_ROUNDS, "--port", port, "--temperature", T]
    (s.TRAINING / f"Unreal-{name}.log").unlink(missing_ok=True)
    s.finish([s.run_pair(name, learner, s.unreal_args(name, port, 1, pool), port)])
    text = (s.TRAINING / f"Unreal-{name}.log").read_text(encoding="utf-8", errors="ignore")
    results = [int(m) for m in re.findall(r"Duel round=\d+ result=(\d)", text)][:s.EVAL_ROUNDS]
    acts = collections.Counter(int(a) for a in re.findall(r"kind=0 action=(\d+)", text) if int(a) >= 5)
    n = sum(acts.values())
    entropy = -sum(c / n * math.log(c / n) for c in acts.values()) / math.log(18) if n else 0.0
    return {"version": version, "T": T, "games": len(results), "wins": results.count(1), "losses": results.count(0),
            "win_rate": results.count(1) / max(1, len(results)), "entropy": entropy,
            "top": [(a, round(c / n, 3)) for a, c in acts.most_common(5)] if n else []}


def main():
    say(f"overnight start, T*={T_STAR}, last version {LAST}")
    try:
        s.main(LAST)
    except Exception:
        say("chain failed:\n" + traceback.format_exc())
    versions = [v for v in range(FIRST, LAST + 1) if (s.MODELS / f"{PREFIX}{v}_opening_q.npy").exists()]
    pool = ",".join(f"{PREFIX}{i}" for i in range(POOL_SIZE))
    rows = []
    for v in versions:
        for T in (0.0, T_STAR):
            try:
                rows.append(evaluate(v, T, pool))
                say(json.dumps(rows[-1]))
            except Exception:
                say(f"eval dw{v} T={T} failed:\n" + traceback.format_exc())
    out.write_text(json.dumps(rows, indent=2), encoding="utf-8")
    at_t = [r for r in rows if r["T"] == T_STAR]
    best = max(at_t, key=lambda r: r["win_rate"] + 0.25 * r["entropy"]) if at_t else None
    if best:
        v = best["version"]
        for kind in ("opening", "defense"):
            shutil.copy(s.MODELS / f"{PREFIX}{v}_{kind}_q.npy", s.MODELS / f"best_{kind}_q.npy")
            shutil.copy(s.MODELS / f"{PREFIX}{v}_{kind}.bin", s.MODELS / f"best_{kind}.bin")
        (s.MODELS / "best_info.json").write_text(json.dumps({"source": f"{PREFIX}{v}", "T": T_STAR, **best}, indent=2))
    lines = ["# Overnight report", "", f"Generated {time.strftime('%Y-%m-%d %H:%M')}. Environment: SP x1.3, combo ramp 0.6..1.0, HP 5, "
             "pool dw0..dw10 as opponents (benchmark), boss seat, 144 games per row.", "",
             "| version | T | win | loss | draw | win rate | entropy | top attacks |", "|---|---|---|---|---|---|---|---|"]
    for r in rows:
        top = ", ".join(f"{a}:{p:.0%}" for a, p in r["top"])
        lines.append(f"| dw{r['version']} | {r['T']} | {r['wins']} | {r['losses']} | {r['games'] - r['wins'] - r['losses']} | "
                     f"{r['win_rate']:.1%} | {r['entropy']:.2f} | {top} |")
    lines += ["", f"Selected (win rate + 0.25 x entropy at T={T_STAR}): " + (f"dw{best['version']} -> models/best_*" if best else "none")]
    REPORT.write_text("\n".join(lines) + "\n", encoding="utf-8")
    subprocess.run(["git", "add", str(REPORT)], cwd=s.ROOT)
    subprocess.run(["git", "commit", "-m", "Overnight report: dw chain candidates, benchmark and selected model\n\n"
                    "Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>"], cwd=s.ROOT)
    subprocess.run(["git", "push"], cwd=s.ROOT)
    say("overnight finished")


if __name__ == "__main__":
    main()
