"""Run one animation test scenario in PIE and build contact sheets from the screenshots it requests.
usage: python duel_scenario.py <scenario 1-8> <seconds> [cvar=value ...]
  1 guard up/down   2 locomotion 8 dirs x walk/run/crouch/guard   3 player's 18 attacks   4 boss's attacks   5 parries of the boss's attacks   6 death (duel.DeathWho 0 boss / 1 player)   7 posture break (same DeathWho)   8 dodges B/L/R"""
import glob, os, re, shutil, sys, time, collections
sys.path.insert(0, os.path.dirname(__file__))
from duel_session import call, py  # noqa: E402

AUTO = r"E:\EL\RL_UNREAL\Saved\DuelShots\auto"
SHEETS = r"E:\EL\RL_UNREAL\Saved\DuelShots\sheets"

def sheets(prefix_re, tag, cols=7, scale=0.55, crop=(0.30, 0.22, 0.70, 0.92)):
    from PIL import Image
    groups = collections.OrderedDict()
    for f in sorted(glob.glob(os.path.join(AUTO, "*.png"))):
        name = os.path.basename(f)[:-4]
        m = re.match(prefix_re, name)
        if m:
            groups.setdefault(m.group(1), []).append(f)
    os.makedirs(SHEETS, exist_ok=True)
    made = []
    for key, files in groups.items():
        ims = [Image.open(f) for f in files]
        ims = [im.crop((int(im.width * crop[0]), int(im.height * crop[1]), int(im.width * crop[2]), int(im.height * crop[3]))) for im in ims]
        ims = [im.resize((int(im.width * scale), int(im.height * scale))) for im in ims]
        w, h = ims[0].size
        rows = (len(ims) + cols - 1) // cols
        sheet = Image.new("RGB", (w * min(cols, len(ims)), h * rows))
        for i, im in enumerate(ims):
            sheet.paste(im, ((i % cols) * w, (i // cols) * h))
        out = os.path.join(SHEETS, "%s_%s.png" % (tag, key))
        sheet.save(out)
        made.append(out)
    return made

def retry(fn, tries=4):
    # The editor can be slow to answer while it flushes queued screenshots at the end of a run.
    for i in range(tries):
        try:
            return fn()
        except (TimeoutError, OSError) as e:
            print("retry after", type(e).__name__)
            time.sleep(5)
    return fn()

def main():
    scenario = int(sys.argv[1])
    seconds = float(sys.argv[2])
    extra = sys.argv[3:]
    tag = next((e.split("=", 1)[1] for e in extra if e.startswith("tag=")), "s%d" % scenario)
    extra = [e for e in extra if not e.startswith("tag=")]
    base = {1: ["duel.BossIdle=1"], 2: ["duel.BossIdle=1"], 3: ["duel.BossIdle=1"], 4: ["duel.BossCycle=1"], 5: ["duel.BossCycle=1"], 6: ["duel.BossIdle=1", "duel.God=0"], 7: ["duel.BossIdle=1"], 8: ["duel.BossIdle=1"]}[scenario]
    cvars = ["duel.AutoPlayer=0", "duel.God=1", "duel.Scenario=%d" % scenario] + base + extra
    shutil.rmtree(AUTO, ignore_errors=True)
    os.makedirs(AUTO, exist_ok=True)
    py("import unreal\n" + "\n".join("unreal.SystemLibrary.execute_console_command(None, %r)" % c.replace("=", " ") for c in cvars))
    call("pie_start")
    time.sleep(seconds)
    retry(lambda: call("pie_stop", timeout=90))
    time.sleep(2)
    # reset test CVars so a normal Play is unaffected
    retry(lambda: py("import unreal\n" + "\n".join("unreal.SystemLibrary.execute_console_command(None, %r)" % c for c in
       ["duel.Scenario 0", "duel.God 0", "duel.GodPosture 1", "duel.BossIdle 0", "duel.BossCycle 0", "duel.DeathWho 0", "duel.DeathClip -1"])))
    n = len(glob.glob(os.path.join(AUTO, "*.png")))
    pattern = {1: r"(guard_(?:up|down))_", 2: r"(loco_[a-z]+)_", 3: r"(patk_AM_Boss_[A-Za-z0-9_]+?)_\d\d", 4: r"(batk_AM_Boss_[A-Za-z0-9_]+?)_\d\d", 5: r"(parry_\d\d_.+)_\d{3}$", 6: r"(death)_", 7: r"(groggy_\d+)_", 8: r"(dodge_\d[BLR])_"}[scenario]
    for f in sheets(pattern, tag):
        print(f)
    print("shots", n)

if __name__ == "__main__":
    if sys.argv[1] == "sheets":
        for f in sheets(sys.argv[2], sys.argv[3]): print(f)
    else:
        main()
