"""One measured play session in the running editor (UnrealMCP socket):
set CVars, start PIE with the autopilot player, capture frame bursts, stop, and summarise DuelMetric lines.
usage: python duel_session.py <tag> [seconds] [bursts] [cvar=value ...]"""
import json, os, re, socket, subprocess, sys, time, collections

LOG = r"E:\EL\RL_UNREAL\Saved\Logs\RL_UNREAL.log"
SHOT = r"E:\EL\RL_UNREAL\Tools\shot.ps1"

def call(kind, params=None, timeout=30):
    s = socket.create_connection(("127.0.0.1", 55557), 5)
    s.sendall(json.dumps({"type": kind, "params": params or {}}).encode())
    s.settimeout(timeout)
    data = b""
    while True:
        chunk = s.recv(65536)
        if not chunk:
            break
        data += chunk
        try:
            return json.loads(data)
        except ValueError:
            pass
    return json.loads(data)

def py(code):
    return call("run_python", {"code": code})

def main():
    tag = sys.argv[1]
    seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 60
    bursts = int(sys.argv[3]) if len(sys.argv) > 3 else 3
    cvars = ["duel.AutoPlayer=1"] + sys.argv[4:]
    cmds = "\n".join("unreal.SystemLibrary.execute_console_command(None, %r)" % c.replace("=", " ") for c in cvars)
    py("import unreal\n" + cmds)
    start = os.path.getsize(LOG)
    call("pie_start")
    for _ in range(40):
        time.sleep(0.5)
        if call("pie_status")["result"].get("running"):
            break
    t0 = time.time()
    shots = []
    marks = [seconds * (i + 1) / (bursts + 1) for i in range(bursts)]
    for i, m in enumerate(marks):
        time.sleep(max(0, m - (time.time() - t0)))
        out = subprocess.run(["powershell", "-ExecutionPolicy", "Bypass", "-File", SHOT, "%s_b%d" % (tag, i), "6", "120", "0.6"],
                             capture_output=True, text=True).stdout.split()
        shots += out
        try:
            from PIL import Image
            ims = [Image.open(f) for f in out]
            if ims:
                w, h = ims[0].size
                sheet = Image.new("RGB", (w * 3, h * ((len(ims) + 2) // 3)))
                for j, im in enumerate(ims):
                    sheet.paste(im, ((j % 3) * w, (j // 3) * h))
                sheet.save(r"E:\EL\RL_UNREAL\Saved\DuelShots\sheet_%s_b%d.png" % (tag, i))
        except Exception as e:
            print("sheet failed", e)
    time.sleep(max(0, seconds - (time.time() - t0)))
    call("pie_stop")
    time.sleep(1.5)
    with open(LOG, "rb") as f:
        f.seek(start)
        text = f.read().decode("utf-8", "replace")
    windows = collections.Counter()
    per_attack = collections.defaultdict(collections.Counter)
    dists = collections.defaultdict(list)
    for m in re.finditer(r"DuelMetric window who=(\w+) attack=(\S+) idx=(\d+) outcome=(\w+) mindist=(\d+)", text):
        who, attack, idx, outcome, dist = m.groups()
        windows[(who, outcome)] += 1
        per_attack[(who, attack)][outcome] += 1
        if outcome == "whiff":
            dists[(who, attack)].append(int(dist))
    summaries = re.findall(r"DuelMetric summary (.*)", text)
    results = re.findall(r"DuelResult (.*)", text)
    smooth = smooth_report(text)
    report = {
        "tag": tag, "seconds": seconds,
        "windows": {"%s/%s" % k: v for k, v in sorted(windows.items())},
        "per_attack": {"%s/%s" % k: dict(v) for k, v in sorted(per_attack.items())},
        "whiff_dist": {"%s/%s" % k: sorted(v) for k, v in sorted(dists.items())},
        "last_summary": summaries[-2:], "results": results,
        "lifts": re.findall(r"DuelMetric lift (.*)", text),
        "hitches": [int(x) for x in re.findall(r"DuelMetric hitch ms=(\d+)", text)],
        "boss_decisions": len(re.findall(r"DuelBoss kind=", text)),
        "errors": [l for l in text.splitlines() if "Error" in l and "DuelMetric" not in l][:8],
        "shots": shots,
        "smooth": smooth,
    }
    out = r"E:\EL\RL_UNREAL\Saved\DuelShots\%s_report.json" % tag
    with open(out, "w", encoding="utf-8") as f:
        json.dump(report, f, indent=1, ensure_ascii=False)
    print(json.dumps({k: report[k] for k in ("windows", "last_summary", "results", "lifts", "hitches", "boss_decisions", "errors", "smooth")}, ensure_ascii=False))
    print(out)

def smooth_report(text, limit=None):
    """Transition smoothness from DuelMetric transition lines: body (head/pelvis) and hand peak accelerations (m/s^2)
    in the 0.3 s after each montage change; rough = body peak above the steady-motion p99 (median over rounds)."""
    out = {}
    for who in ("boss", "player"):
        rows = [(f, t, float(b), float(h)) for f, t, b, h in re.findall(r"DuelMetric transition who=%s from=(\S+) to=(\S+) body=(\d+) hand=(\d+)" % who, text)]
        steady = sorted(float(x) for x in re.findall(r"DuelMetric smooth who=%s .*?steady_body_p99=(\d+)" % who, text))
        lim = limit or (steady[len(steady) // 2] if steady else 0)
        if not rows:
            continue
        body = sorted(r[2] for r in rows); hand = sorted(r[3] for r in rows)
        pct = lambda v, p: v[min(len(v) - 1, int(p * (len(v) - 1)))]
        pairs = collections.Counter()
        for f, t, b, h in rows:
            if b > lim: pairs["%s>%s" % (f, t)] += 1
        out[who] = {"n": len(rows), "rough": sum(r[2] > lim for r in rows), "limit": lim, "body_p50": pct(body, .5), "body_p90": pct(body, .9),
                    "hand_p50": pct(hand, .5), "hand_p90": pct(hand, .9), "worst": pairs.most_common(6)}
    return out

if __name__ == "__main__":
    main()
