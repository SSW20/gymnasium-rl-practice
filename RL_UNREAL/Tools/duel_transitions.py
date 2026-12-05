"""Watch the duel frame by frame at its rough motion transitions.
usage: python duel_transitions.py <tag> <seconds> [threshold=350] [shots=10] [cvar=value ...]
The autopilot plays with a fixed 1/60 s game step (duel.FixedStep, so taking screenshots does not change the timing) and
every motion transition of either fighter starts a burst of `shots` screenshots, one per frame (duel.SnapTransitions).
Afterwards the transitions whose body acceleration (DuelMetric transition body=, m/s^2) exceeds `threshold` get one strip
each in Saved/DuelShots/sheets/<tag>_tr<seq>_<who>_<from>_to_<to>.png (frames left to right, 1/60 s apart)."""
import glob, os, re, shutil, sys, time
sys.path.insert(0, os.path.dirname(__file__))
from duel_session import call, py, LOG  # noqa: E402
from duel_scenario import AUTO, SHEETS, retry  # noqa: E402


def strip(files, out, crop=(0.12, 0.08, 0.88, 0.96), scale=0.42, box=(360, 460)):
    """Frames side by side. A shot named ..._p<x>_<y> (the subject's pelvis on screen) is cropped to a close-up around it."""
    from PIL import Image, ImageDraw
    ims = []
    for f in files:
        im = Image.open(f)
        m = re.search(r"_p(-?\d+)_(-?\d+)\.png$", f)
        if m and int(m.group(1)) >= 0:
            x, y = int(m.group(1)), int(m.group(2)) - box[1] // 6
            im = im.crop((x - box[0] // 2, y - box[1] // 2, x + box[0] // 2, y + box[1] // 2))
        else:
            im = im.crop((int(im.width * crop[0]), int(im.height * crop[1]), int(im.width * crop[2]), int(im.height * crop[3])))
            im = im.resize((int(im.width * scale), int(im.height * scale)))
        ims.append(im)
    w, h = ims[0].size
    cols = min(10, len(ims))
    rows = (len(ims) + cols - 1) // cols
    sheet = Image.new("RGB", (w * cols, h * rows))
    for i, im in enumerate(ims):
        ImageDraw.Draw(im).text((6, 6), "f%d" % i, fill=(255, 40, 40))
        sheet.paste(im, ((i % cols) * w, (i // cols) * h))
    sheet.save(out)


def main():
    tag, seconds = sys.argv[1], float(sys.argv[2])
    args = sys.argv[3:]
    opt = {"threshold": "350", "shots": "10"}
    extra = []
    for a in args:
        k, v = a.split("=", 1)
        if k in opt: opt[k] = v
        else: extra.append(a)
    threshold, shots = float(opt["threshold"]), int(opt["shots"])
    cvars = ["duel.AutoPlayer=1", "duel.FixedStep=60", "duel.SnapEvery=1", "duel.SnapTransitions=%d" % shots] + extra
    shutil.rmtree(AUTO, ignore_errors=True)
    os.makedirs(AUTO, exist_ok=True)
    start = os.path.getsize(LOG)
    py("import unreal\n" + "\n".join("unreal.SystemLibrary.execute_console_command(None, %r)" % c.replace("=", " ") for c in cvars))
    call("pie_start")
    time.sleep(seconds)
    retry(lambda: call("pie_stop", timeout=90))
    time.sleep(3)
    retry(lambda: py("import unreal\n" + "\n".join("unreal.SystemLibrary.execute_console_command(None, %r)" % c for c in
        ["duel.AutoPlayer 0", "duel.FixedStep 0", "duel.SnapEvery 3", "duel.SnapTransitions 0"])))
    with open(LOG, "rb") as f:
        f.seek(start)
        text = f.read().decode("utf-8", "replace")
    rows = re.findall(r"DuelMetric transition who=(\w+) from=(\S+) to=(\S+) body=(\d+) hand=(\d+) seq=(\d+) peak=(\S+)", text)
    rough = sorted((r for r in rows if float(r[3]) > threshold), key=lambda r: -float(r[3]))
    os.makedirs(SHEETS, exist_ok=True)
    print("transitions", len(rows), "rough", len(rough), "shots", len(glob.glob(os.path.join(AUTO, "*.png"))))
    for who, a, b, body, hand, seq, peak in rough:
        files = sorted(glob.glob(os.path.join(AUTO, "tr%04d_*.png" % int(seq))))
        out = ""
        if files:
            out = os.path.join(SHEETS, "%s_tr%04d_%s_%s_to_%s.png" % (tag, int(seq), who, a, b))
            strip(files, out)
        print("%-6s %-44s body=%-5s hand=%-5s peak=%s seq=%s %s" % (who, a + ">" + b, body, hand, peak, seq, os.path.basename(out)))


if __name__ == "__main__":
    main()
