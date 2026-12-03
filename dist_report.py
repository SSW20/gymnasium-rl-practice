"""Attack-choice distribution of a boss from Unreal logs: shares, normalized entropy, per opponent archetype.

Usage: python dist_report.py <Unreal log> [more logs...]   (BossAction lines, opening decisions kind=0, actions 5..22)
Normalized entropy is H / log(number of attack actions) over the attack actions only: 1 = perfectly even, 0 = one move.
"""
import collections
import math
import re
import sys

ATTACKS = range(5, 23)
ARCHETYPES = ("aggressor", "turtle", "dodger", "punisher")


def entropy(counter):
    total = sum(counter.values())
    if not total:
        return 0.0
    return -sum(c / total * math.log(c / total) for c in counter.values() if c) / math.log(len(ATTACKS))


def main(paths):
    text = "".join(open(p, encoding="utf-8", errors="ignore").read() for p in paths)
    rows = re.findall(r"BossAction round=\d+ archetype=(\d) kind=0 action=(\d+)", text)
    attacks = [(int(a), int(x)) for a, x in rows if int(x) in ATTACKS]
    total = collections.Counter(x for _, x in attacks)
    n = sum(total.values())
    print(f"attack decisions {n}  moves excluded  normalized entropy {entropy(total):.2f}")
    print("top:", ", ".join(f"{a}:{c / n:.0%}" for a, c in total.most_common(6)))
    for arch in range(4):
        per = collections.Counter(x for a, x in attacks if a == arch)
        m = sum(per.values())
        if m:
            print(f"  {ARCHETYPES[arch]:<9} n={m:<5} entropy {entropy(per):.2f}  top: "
                  + ", ".join(f"{a}:{c / m:.0%}" for a, c in per.most_common(3)))
    # how different are the opponent types? total variation distance between archetype distributions
    dists = []
    for arch in range(4):
        per = collections.Counter(x for a, x in attacks if a == arch)
        m = sum(per.values())
        if m:
            dists.append({x: per[x] / m for x in ATTACKS})
    if len(dists) > 1:
        pairs = [0.5 * sum(abs(d1[x] - d2[x]) for x in ATTACKS) for i, d1 in enumerate(dists) for d2 in dists[i + 1:]]
        print(f"  differentiation across opponent types (mean total variation) {sum(pairs) / len(pairs):.2f}")


if __name__ == "__main__":
    main(sys.argv[1:])
