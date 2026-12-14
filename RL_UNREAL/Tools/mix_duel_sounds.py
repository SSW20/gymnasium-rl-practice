"""Layers downloaded game sounds into the duel's blade sounds: python mix_duel_sounds.py [A|B|C]

Run after make_duel_sounds.py (which writes the synthesized set): this replaces the guard, parry, deflect, hit, swing and
posture-break files in Saved/DuelAudio with layered versions, and writes every style to Saved/DuelAudio/samples to compare.
Then import_duel_sounds.py (in the editor).

Sources (not in git; put the WAVs in Saved/DuelAudio/src/mixkit): https://mixkit.co/free-sound-effects/sword/
under the Mixkit Sound Effects Free License (video games allowed): 2160 Metallic sword strike, 2789 Samurai Sword Impact,
2795 Heavy sword smashes metal, 2788 Sword cutting flesh, 2796 Sword gore slash hit, 2792 Fast sword whoosh.

Styles: A sharp and ringing, B grounded and heavy, C flashy double strike.
"""
import sys
import wave
from pathlib import Path

import numpy as np

from make_duel_sounds import SR, SWING_PEAK, at, band, blade, grains, loudness, reverb, rng_for, shaped_noise, sheet, swing, thump, times, write

OUT = Path(__file__).resolve().parent.parent / "Saved" / "DuelAudio"
IDS = {"strike": 2160, "samurai": 2789, "smash": 2795, "flesh": 2788, "gore": 2796, "whoosh": 2792}
# Seconds into each file where the blades (or the blade and the body) meet; what comes before is its own swing.
CONTACT = {"strike": 0.0215, "samurai": 0.1735, "smash": 0.2020, "flesh": 0.1265, "gore": 0.1060}


def load(name):
    with wave.open(str(OUT / "src" / "mixkit" / f"{IDS[name]}.wav")) as w:
        rate = w.getframerate()
        x = np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, w.getnchannels()).mean(axis=1) / 32768
    return repitch(x, rate / SR)


def repitch(x, ratio):
    """Plays x ratio times as fast (higher and shorter)."""
    size = len(x)
    up = np.fft.irfft(np.fft.rfft(x), 4 * size) * 4
    if ratio > 1:
        f = np.fft.rfftfreq(len(up), 1 / (4 * SR))
        up = np.fft.irfft(np.fft.rfft(up) * (f < 0.49 * SR / ratio), len(up))
    return np.interp(np.arange(0, size - 1, ratio) * 4, np.arange(len(up)), up)


def eq(x, low=None, high=None, peak=None, gain=0.0, order=2):
    """low / high: -3 dB corners of a high-pass / low-pass; peak, gain: a bell of gain dB, one octave wide."""
    size = 2 * len(x)
    f = np.maximum(np.fft.rfftfreq(size, 1 / SR), 1.0)
    g = np.ones(len(f))
    if low:
        g /= np.sqrt(1 + (low / f) ** (2 * order))
    if high:
        g /= np.sqrt(1 + (f / high) ** (2 * order))
    if peak:
        g *= 10 ** (gain / 20 * band(f, peak, 0.5))
    return np.fft.irfft(np.fft.rfft(x, size) * g, size)[:len(x)]


def contact(name, ratio=1.0, hold=None, fall=None):
    """The sound from its contact on. hold, fall: after hold seconds it dies away with a time constant of fall seconds."""
    x = load(name)[int(CONTACT[name] * SR):]
    x = repitch(x, ratio)
    x = x * np.minimum(1, np.arange(len(x)) / (0.0006 * SR))
    if fall:
        x = x * np.exp(-np.clip(np.arange(len(x)) / SR - (hold or 0), 0, None) / fall)
    return x


def ring(rng, name, seconds, fall, low, high, count=14, ratio=1.0):
    """The metal of a recording made to sing on: its strongest tones between low and high Hz, each dying away in fall seconds."""
    x = load(name)
    piece = x[int((CONTACT[name] + 0.04) * SR):int((CONTACT[name] + 0.34) * SR)]
    power = np.abs(np.fft.rfft(piece * np.hanning(len(piece)), 4 * len(piece)))
    f = np.fft.rfftfreq(4 * len(piece), 1 / SR)
    power[(f * ratio < low) | (f * ratio > high)] = 0
    t = times(seconds)
    out = np.zeros(len(t))
    for _ in range(count):
        k = int(np.argmax(power))
        if power[k] <= 0:
            break
        tone, level = f[k] * ratio, power[k]
        power[max(0, k - 40):k + 41] = 0
        life = fall * rng.uniform(0.6, 1.2) / (1 + (tone / 7000) ** 2)
        beat = rng.uniform(1.0, 5.0)
        phase = rng.uniform(0, 2 * np.pi, 2)
        out += level ** 0.6 * np.exp(-t / life) * (np.sin(2 * np.pi * tone * t + phase[0]) + 0.5 * np.sin(2 * np.pi * (tone + beat) * t + phase[1]))
    return out / np.max(np.abs(out)) * np.minimum(1, t / 0.001)


def sparks(rng, seconds):
    return grains(rng, seconds, 8200, 0.35, 90, 0.0012, lambda t: np.exp(-t / (0.3 * seconds))) + 0.35 * shaped_noise(
        rng, seconds, lambda f, t: band(f, 9000, 0.6) * np.exp(-np.clip(t, 0, None) / (0.18 * seconds)), n=256, hop=64)


def mix(seconds, *layers, drive=1.4):
    """layers: (start seconds, level, sound); each sound is brought to a peak of 1 first."""
    out = np.zeros(int(seconds * SR))
    for start, level, x in layers:
        at(out, start, x / np.max(np.abs(x)), level)
    return np.tanh(drive * out) / np.tanh(drive)


def guard(r, style, shift):
    if style == "A":  # a short dry clack: steel stopped dead
        return reverb(r, mix(0.5, (0, 0.8, eq(contact("strike", 0.84 * shift, 0.02, 0.045), 180, 5200)),
                             (0, 0.45, eq(contact("samurai", 0.9 * shift, 0.015, 0.03), 400, 6500)),
                             (0, 0.5, thump(0.18, 230, 88, 0.02, 0.04))), 0.35, 0.07)
    if style == "B":  # the weight of the arms behind it
        return reverb(r, mix(0.55, (0, 0.8, eq(contact("samurai", 0.78 * shift, 0.03, 0.06), 120, 3800)),
                             (0.002, 0.35, eq(contact("strike", 0.7 * shift, 0.02, 0.05), 300, 4200)),
                             (0, 0.8, thump(0.25, 190, 66, 0.025, 0.06))), 0.45, 0.10)
    return reverb(r, mix(0.55, (0, 0.6, eq(contact("strike", 1.05 * shift, 0.015, 0.04), 300, 8000)),
                         (0.022, 0.7, eq(contact("smash", 0.95 * shift, 0.03, 0.05), 250, 6500)),
                         (0, 0.45, thump(0.16, 240, 95, 0.02, 0.035))), 0.4, 0.09)


def parry(r, style, shift):
    if style == "A":
        return reverb(r, mix(1.5, (0, 0.75, eq(contact("strike", 1.32 * shift, 0.03, 0.12), 700, peak=4200, gain=4)),
                             (0, 0.5, eq(contact("samurai", 1.12 * shift, 0.03, 0.10), 350)),
                             (0.004, 0.42, ring(r, "strike", 1.4, 0.30, 2300, 7500, 12, 1.32 * shift)),
                             (0.002, 0.4, sparks(r, 0.3)), (0, 0.35, thump(0.12, 260, 110, 0.015, 0.03))), 0.9, 0.12, 6000)
    if style == "B":
        return reverb(r, mix(1.2, (0, 0.85, eq(contact("samurai", 0.98 * shift, 0.08, 0.12), 110)),
                             (0.001, 0.5, eq(contact("strike", 1.0 * shift, 0.04, 0.10), 400, 9000)),
                             (0.004, 0.2, ring(r, "samurai", 0.9, 0.16, 1500, 5500, 10, 0.98 * shift)),
                             (0, 0.55, thump(0.22, 210, 78, 0.02, 0.05))), 0.8, 0.13, 4000)
    return reverb(r, mix(1.8, (0, 0.6, eq(contact("strike", 1.55 * shift, 0.02, 0.08), 900)),
                         (0.026, 0.8, eq(contact("smash", 1.2 * shift, 0.08, 0.16), 260)),
                         (0.026, 0.42, ring(r, "smash", 1.7, 0.36, 1700, 8000, 16, 1.2 * shift)),
                         (0.026, 0.35, sparks(r, 0.35)), (0.02, 0.4, thump(0.16, 240, 92, 0.02, 0.04))), 1.1, 0.16, 6000)


def deflect(r, style, shift):
    boom = eq(thump(0.7, 170, 52, 0.04, 0.13), 45)
    if style == "A":
        return reverb(r, mix(2.4, (0, 0.75, eq(contact("strike", 1.18 * shift, 0.04, 0.18), 500, peak=4000, gain=4)),
                             (0, 0.65, eq(contact("smash", 1.0 * shift, 0.08, 0.16), 160)),
                             (0.004, 0.5, ring(r, "strike", 2.3, 0.55, 2000, 7500, 14, 1.18 * shift)),
                             (0.002, 0.4, sparks(r, 0.45)), (0, 0.5, boom)), 1.4, 0.18, 6000)
    if style == "B":
        return reverb(r, mix(2.2, (0, 0.8, contact("samurai", 0.86 * shift, 0.10, 0.18)), (0.003, 0.6, eq(contact("smash", 0.82 * shift, 0.08, 0.16), 120)),
                             (0.004, 0.3, ring(r, "samurai", 2.0, 0.34, 1200, 5000, 12, 0.86 * shift)), (0, 0.6, boom)), 1.5, 0.2, 3600)
    return reverb(r, mix(2.6, (0, 0.6, eq(contact("strike", 1.5 * shift, 0.02, 0.08), 800)), (0.030, 0.85, eq(contact("smash", 1.08 * shift, 0.12, 0.22), 160)),
                         (0.060, 0.5, eq(contact("samurai", 1.25 * shift, 0.05, 0.14), 500)),
                         (0.030, 0.5, ring(r, "smash", 2.5, 0.6, 1500, 8000, 18, 1.08 * shift)), (0.03, 0.5, sparks(r, 0.6)), (0.028, 0.5, boom)), 1.7, 0.22, 6000)


def hit(r, heavy, shift):
    blade_in = eq(load("flesh")[int(0.044 * SR):int(0.118 * SR)], 900)
    blade_in = repitch(blade_in * np.linspace(1, 0, len(blade_in)) ** 0.5, shift)
    flesh = contact("flesh", (0.86 if heavy else 1.0) * shift, 0.16, 0.10)
    layers = [(0, 0.5, blade_in), (0.004, 0.9, flesh), (0.002, 1.0 if heavy else 0.7, thump(0.35, 190, 50 if heavy else 64, 0.03, 0.09 if heavy else 0.06))]
    if heavy:
        layers.append((0, 0.6, eq(contact("gore", 0.92 * shift, 0.30, 0.14), 140)))
    return reverb(r, mix(0.95 if heavy else 0.6, *layers, drive=1.7), 0.4, 0.08)


def air(r, heavy, kind, shift):
    """The swings that come before the contacts in the sources, over the synthesized rush of air; loudest at SWING_PEAK."""
    start, stop, top = {"samurai": (0.043, 0.168, 0.100), "smash": (0.079, 0.200, 0.138), "gore": (0.004, 0.170, 0.112), "whoosh": (0.0, 0.068, 0.036)}[kind]
    x = load(kind)[int(start * SR):int(stop * SR)]
    x = x * np.minimum(1, np.arange(len(x))[::-1] / (0.05 * SR)) ** 1.5 * np.minimum(1, np.arange(len(x)) / (0.03 * SR)) ** 1.5
    ratio = (0.62 if heavy else 0.85) * shift * (0.6 if kind == "whoosh" else 1.0)
    x = repitch(x, ratio)
    out = np.zeros(int(0.75 * SR))
    at(out, max(0.0, SWING_PEAK - (top - start) / ratio), x / np.max(np.abs(x)), 0.9)
    rush = swing(r, 240 if heavy else 420, 1000 if heavy else 1600, 0.05, 0.09 if heavy else 0.06, 0.2, 0.8 if heavy else 0.4)
    at(out, 0, rush / np.max(np.abs(rush)), 0.55)
    return reverb(r, np.tanh(1.3 * out), 0.35, 0.07)


def broken(r, shift):
    layers = [(0, 0.9, eq(contact("smash", 0.66 * shift, 0.06, 0.12), 90, 4500)), (0, 0.9, thump(0.6, 200, 52, 0.04, 0.13))]
    when = 0.03
    for k in range(5):
        layers.append((when, 0.4 * 0.75 ** k, blade(r, 0.25, 0.12, 0.9, r.uniform(0.9, 1.2))))
        when += r.uniform(0.028, 0.06)
    return reverb(r, mix(1.1, *layers, drive=1.6), 0.9, 0.16)


def finish(x, ear):
    """To a loudness of ear dBA (loudest 1/8 s); what would pass full scale is rounded off instead of clipped."""
    level = np.abs(x) > 10 ** (-58 / 20) * np.max(np.abs(x))
    x = x[:min(len(x), int(np.max(np.nonzero(level)[0])) + int(0.03 * SR))]
    x = eq(x, 30)
    for _ in range(4):
        x = x * 10 ** ((ear - loudness(x)) / 20)
        over = np.abs(x) > 0.7
        x = np.where(over, np.sign(x) * (0.7 + 0.28 * np.tanh((np.abs(x) - 0.7) / 0.28)), x)
    x[-int(0.02 * SR):] *= np.linspace(1, 0, int(0.02 * SR))
    return x


SHIFTS = (1.0, 0.955, 1.04, 0.98)


def build(style):
    sounds = {}
    for i, shift in enumerate(SHIFTS):
        n = i + 1
        sounds[f"Guard_{n}"] = finish(guard(rng_for(f"mixG{style}{n}"), style, shift), -15.5)
        sounds[f"Parry_{n}"] = finish(parry(rng_for(f"mixP{style}{n}"), style, shift), -11.5)
        sounds[f"Hit_{n}"] = finish(hit(rng_for(f"mixH{n}"), False, shift), -13.5)
        sounds[f"HitHeavy_{n}"] = finish(hit(rng_for(f"mixX{n}"), True, shift), -12)
        sounds[f"Swing_Light_{n}"] = finish(air(rng_for(f"mixL{n}"), False, ("samurai", "whoosh", "smash", "samurai")[i], (1.0, 1.0, 1.0, 1.12)[i]), -19)
        sounds[f"Swing_Heavy_{n}"] = finish(air(rng_for(f"mixV{n}"), True, ("smash", "gore", "samurai", "smash")[i], (1.0, 1.0, 0.95, 1.12)[i]), -16)
    for i, shift in enumerate(SHIFTS[:2]):
        sounds[f"Deflect_{i + 1}"] = finish(deflect(rng_for(f"mixD{style}{i}"), style, shift), -10.5)
        sounds[f"Break_{i + 1}"] = finish(broken(rng_for(f"mixB{i}"), shift), -13)
    return sounds


def main():
    chosen = sys.argv[1].upper() if len(sys.argv) > 1 else "A"
    (OUT / "samples").mkdir(exist_ok=True)
    everything = {}
    for style in "ABC":
        sounds = build(style)
        for family in ("Guard", "Parry", "Deflect"):
            everything[f"{family}_{style}_1"] = sounds[f"{family}_1"]
        if style == "A":
            for family in ("Hit", "HitHeavy", "Swing_Light", "Swing_Heavy", "Break"):
                everything[f"{family}_1"] = sounds[f"{family}_1"]
        if style == chosen:
            for name, x in sounds.items():
                write(OUT / f"{name}.wav", x)
    for name, x in everything.items():
        write(OUT / "samples" / f"{name}.wav", x)
        f = np.fft.rfftfreq(len(x), 1 / SR)
        p = np.abs(np.fft.rfft(x)) ** 2
        env = np.abs(x)
        print(f"{name:14s} {len(x) / SR:4.2f}s peak {20 * np.log10(env.max()):5.1f} ear {loudness(x):6.1f} dBA  peak at {1000 * np.argmax(env) / SR:4.0f} ms  "
              + " ".join(f"{100 * p[(f >= a) & (f < b)].sum() / p.sum():3.0f}%" for a, b in ((20, 150), (150, 600), (600, 2000), (2000, 5000), (5000, 16000))))
    sheet(everything, OUT / "samples" / "sheet.png")
    print("style", chosen, "written to", OUT)


if __name__ == "__main__":
    main()
