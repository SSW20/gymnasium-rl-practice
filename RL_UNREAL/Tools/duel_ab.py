"""A/B autopilot sessions: the polished duel (default CVars) against the pre-polish behaviour.
usage: python duel_ab.py <runs per side> <seconds> -> Saved/DuelShots/ab_summary.json"""
import json, re, subprocess, sys, collections, os

HERE = os.path.dirname(os.path.abspath(__file__))
OLD = ["duel.BossTempo=0", "duel.BossReachAssist=0", "duel.ParryRecoil=0", "duel.BossLocoAnim=0"]
NEW = ["duel.BossTempo=1", "duel.BossReachAssist=1", "duel.ParryRecoil=0.7", "duel.BossLocoAnim=1"]

def run(tag, seconds, cvars):
    out = subprocess.run([sys.executable, os.path.join(HERE, "duel_session.py"), tag, str(seconds), "0"] + cvars,
                         capture_output=True, text=True).stdout
    path = re.search(r"(E:\\.*_report\.json)", out)
    return json.load(open(path.group(1), encoding="utf-8")) if path else {"error": out[-500:]}

def main():
    runs, seconds = int(sys.argv[1]), float(sys.argv[2])
    total = {"old": collections.Counter(), "new": collections.Counter()}
    results = {"old": [], "new": []}
    for i in range(runs):
        for side, cvars in (("old", OLD), ("new", NEW)):
            r = run("ab_%s%d" % (side, i), seconds, cvars)
            for k, v in r.get("windows", {}).items():
                total[side][k] += v
            results[side] += [x.split()[0] + (" " + x.split()[1] if x.startswith("YOU") else "") for x in r.get("results", [])]
            print(side, i, dict(r.get("windows", {})), r.get("results"), flush=True)
    # leave the defaults on afterwards
    subprocess.run([sys.executable, "-c", "import sys; sys.path.insert(0, r'%s'); from duel_session import py; py('import unreal\\n' + '\\n'.join('unreal.SystemLibrary.execute_console_command(None, %%r)' %% c.replace('=', ' ') for c in %r))" % (HERE, NEW + ["duel.AutoPlayer=0"])])
    summary = {"seconds_per_run": seconds, "runs": runs, "windows": {k: dict(v) for k, v in total.items()}, "results": results}
    out = os.path.join(HERE, "..", "Saved", "DuelShots", "ab_summary.json")
    json.dump(summary, open(out, "w", encoding="utf-8"), indent=1)
    print(json.dumps(summary, indent=1))

if __name__ == "__main__":
    main()
