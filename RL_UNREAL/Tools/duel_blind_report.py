"""Blind comparison summary: python duel_blind_report.py [ratings.csv] [--auto]
Rounds rated in /Game/DuelPlay/Lvl_BlindBossDuel (Saved/DuelBlind/ratings.csv). Autopilot rows (auto=1) are left out
unless --auto. Prints, per brain, rounds, mean rating (1 machine-like .. 5 human-like) with its spread, the score
counts and the boss's wins, then how often a difference as large as the one seen comes from shuffling the labels."""
import csv, os, random, statistics, sys

path = next((a for a in sys.argv[1:] if not a.startswith("--")),
            os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Saved", "DuelBlind", "ratings.csv"))
rows = [r for r in csv.DictReader(open(path, encoding="utf-8")) if "--auto" in sys.argv or r["auto"] == "0"]
if not rows:
    sys.exit("no rated rounds yet in " + path)
by = {}
for r in rows:
    by.setdefault(r["brain"], []).append(r)
for brain, rs in sorted(by.items()):
    s = [int(r["rating"]) for r in rs]
    sd = statistics.stdev(s) if len(s) > 1 else 0.0
    counts = " ".join(f"{k}:{s.count(k)}" for k in range(1, 6))
    wins = sum(r["result"] == "YOU_DIED" for r in rs)
    print(f"{brain:8s} rounds={len(s):3d} mean={statistics.mean(s):.2f} sd={sd:.2f} [{counts}] boss won {wins}/{len(s)}")
if len(by) == 2:
    (a, ra), (b, rb) = sorted(by.items())
    x, y = [int(r["rating"]) for r in ra], [int(r["rating"]) for r in rb]
    seen = abs(statistics.mean(x) - statistics.mean(y))
    pool, n, hits = x + y, len(x), 0
    rng = random.Random(1)
    for _ in range(20000):
        rng.shuffle(pool)
        hits += abs(statistics.mean(pool[:n]) - statistics.mean(pool[n:])) >= seen - 1e-9
    print(f"difference {seen:.2f}; by chance alone {hits / 20000:.3f} of the time (under 0.05: unlikely to be luck)")
