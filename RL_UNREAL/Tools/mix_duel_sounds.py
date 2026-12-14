"""Layers downloaded game sounds into the duel's blade sounds: python mix_duel_sounds.py

Run after make_duel_sounds.py (which writes the synthesized set): this replaces the guard, parry, deflect, hit, swing and
posture-break files in Saved/DuelAudio with layered versions. Then import_duel_sounds.py (in the editor).

Sources (not in git; put the WAVs in Saved/DuelAudio/src/mixkit): https://mixkit.co/free-sound-effects/sword/
under the Mixkit Sound Effects Free License (video games allowed): 2160 Metallic sword strike, 2789 Samurai Sword Impact,
2795 Heavy sword smashes metal, 2788 Sword cutting flesh, 2796 Sword gore slash hit, 2792 Fast sword whoosh.
"""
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


def steel(name, ratio, hold, fall, low, high=None, peak=None, gain=0.0):
    return eq(contact(name, ratio, hold, fall), low, high, peak, gain)


# Each variant is another combination of the same steel, not the same sound at another pitch.

def guard(r, n):
    """Bright but short: steel that is stopped. (The first set sat an octave lower and was too dull.)"""
    layers = {
        1: [(0, 0.8, steel("strike", 1.16, 0.02, 0.05, 450, 11000, 3200, 3)), (0, 0.5, steel("samurai", 1.12, 0.02, 0.04, 600)),
            (0.002, 0.22, ring(r, "strike", 0.5, 0.07, 1800, 5200, 10, 1.16)), (0, 0.22, thump(0.1, 340, 170, 0.015, 0.022))],
        2: [(0, 0.8, steel("strike", 1.42, 0.012, 0.030, 800, None, 5000, 4)), (0, 0.5, steel("smash", 1.35, 0.012, 0.030, 700)), (0, 0.18, thump(0.08, 380, 190, 0.012, 0.018))],
        3: [(0, 0.8, steel("samurai", 1.18, 0.035, 0.05, 420)), (0, 0.6, steel("strike", 1.22, 0.02, 0.05, 500)), (0, 0.28, thump(0.12, 320, 150, 0.018, 0.028))],
        4: [(0, 0.8, steel("smash", 1.28, 0.025, 0.045, 520, None, 2800, 3)), (0.001, 0.45, steel("strike", 1.3, 0.01, 0.03, 900)), (0, 0.2, thump(0.1, 350, 170, 0.015, 0.02))],
        5: [(0, 0.75, steel("strike", 1.28, 0.008, 0.025, 700)), (0.017, 0.6, steel("samurai", 1.3, 0.015, 0.04, 650)), (0.034, 0.25, steel("strike", 1.5, 0.006, 0.02, 1000)),
            (0, 0.2, thump(0.1, 340, 170, 0.015, 0.02))],
        6: [(0, 0.7, steel("strike", 1.08, 0.015, 0.04, 600, None, 4200, 5)), (0, 0.45, steel("smash", 1.5, 0.015, 0.03, 1000)),
            (0.002, 0.25, ring(r, "smash", 0.5, 0.06, 2200, 6000, 8, 1.3)), (0, 0.25, thump(0.1, 330, 160, 0.015, 0.024))],
    }[n]
    return reverb(r, mix(0.6, *layers), 0.4, 0.07, 5000)


def parry(r, n):
    """Sharp, then a clear ring that lasts: nothing else in the fight rings like it."""
    layers = {
        1: [(0, 0.75, steel("strike", 1.32, 0.03, 0.12, 700, None, 4200, 4)), (0, 0.5, steel("samurai", 1.12, 0.03, 0.10, 350)),
            (0.004, 0.42, ring(r, "strike", 1.4, 0.30, 2300, 7500, 12, 1.32)), (0.002, 0.4, sparks(r, 0.3)), (0, 0.35, thump(0.12, 260, 110, 0.015, 0.03))],
        2: [(0, 0.8, steel("samurai", 1.26, 0.05, 0.12, 450)), (0, 0.5, steel("strike", 1.5, 0.02, 0.08, 1000)),
            (0.004, 0.4, ring(r, "strike", 1.5, 0.34, 2600, 8000, 12, 1.5)), (0.002, 0.45, sparks(r, 0.35)), (0, 0.3, thump(0.12, 270, 115, 0.015, 0.028))],
        3: [(0, 0.75, steel("strike", 1.24, 0.015, 0.05, 700, None, 4000, 4)), (0.024, 0.6, steel("strike", 1.46, 0.03, 0.12, 900)), (0.052, 0.25, steel("strike", 1.62, 0.01, 0.05, 1200)),
            (0.024, 0.42, ring(r, "strike", 1.4, 0.28, 2300, 7500, 12, 1.46)), (0.002, 0.3, sparks(r, 0.3)), (0, 0.35, thump(0.12, 260, 110, 0.015, 0.03))],
        4: [(0, 0.75, steel("smash", 1.3, 0.06, 0.12, 420)), (0, 0.55, steel("strike", 1.28, 0.02, 0.08, 900)),
            (0.004, 0.42, ring(r, "smash", 1.5, 0.32, 1900, 7500, 14, 1.3)), (0.002, 0.35, sparks(r, 0.3)), (0, 0.4, thump(0.14, 250, 100, 0.018, 0.035))],
        5: [(0, 0.75, steel("strike", 1.4, 0.02, 0.09, 800, None, 4600, 3)), (0.012, 0.5, steel("samurai", 1.38, 0.16, 0.09, 2600)),
            (0.004, 0.46, ring(r, "strike", 1.7, 0.42, 2400, 8000, 14, 1.4)), (0.002, 0.6, sparks(r, 0.5)), (0, 0.3, thump(0.12, 270, 115, 0.015, 0.028))],
        6: [(0, 0.7, steel("strike", 1.18, 0.03, 0.11, 600, None, 3800, 4)), (0, 0.55, steel("samurai", 1.04, 0.04, 0.10, 300)),
            (0.004, 0.42, ring(r, "samurai", 1.3, 0.28, 2000, 7000, 12, 1.2)), (0.002, 0.35, sparks(r, 0.3)), (0, 0.42, thump(0.14, 240, 98, 0.018, 0.035))],
    }[n]
    return reverb(r, mix(1.8, *layers), 0.9, 0.12, 6000)


def deflect(r, n):
    """A parry with the whole weight of the attack in it."""
    boom = eq(thump(0.7, 170, 52, 0.04, 0.13), 45)
    layers = {
        1: [(0, 0.75, steel("strike", 1.18, 0.04, 0.18, 500, None, 4000, 4)), (0, 0.65, steel("smash", 1.0, 0.08, 0.16, 160)),
            (0.004, 0.5, ring(r, "strike", 2.3, 0.55, 2000, 7500, 14, 1.18)), (0.002, 0.4, sparks(r, 0.45)), (0, 0.5, boom)],
        2: [(0, 0.75, steel("smash", 1.14, 0.10, 0.20, 220)), (0, 0.6, steel("strike", 1.36, 0.02, 0.12, 800)),
            (0.004, 0.5, ring(r, "smash", 2.4, 0.60, 1800, 7500, 16, 1.14)), (0.002, 0.5, sparks(r, 0.55)), (0, 0.5, boom)],
        3: [(0, 0.7, steel("strike", 1.3, 0.015, 0.07, 700)), (0.030, 0.8, steel("smash", 1.06, 0.10, 0.20, 180)),
            (0.030, 0.5, ring(r, "strike", 2.4, 0.58, 2000, 8000, 16, 1.3)), (0.03, 0.5, sparks(r, 0.5)), (0.028, 0.5, boom)],
        4: [(0, 0.8, steel("samurai", 1.08, 0.12, 0.18, 200)), (0, 0.6, steel("strike", 1.26, 0.03, 0.14, 700, None, 4200, 4)),
            (0.004, 0.5, ring(r, "strike", 2.4, 0.60, 2200, 7800, 14, 1.26)), (0.002, 0.55, sparks(r, 0.6)), (0, 0.5, boom)],
    }[n]
    return reverb(r, mix(2.5, *layers), 1.4, 0.18, 6000)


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


def build():
    sounds = {}
    for n in range(1, 7):
        sounds[f"Guard_{n}"] = finish(guard(rng_for(f"guard{n}"), n), -13.5)
        sounds[f"Parry_{n}"] = finish(parry(rng_for(f"parry{n}"), n), -11.5)
    for n in range(1, 5):
        sounds[f"Deflect_{n}"] = finish(deflect(rng_for(f"deflect{n}"), n), -10.5)
    for i, shift in enumerate(SHIFTS):
        n = i + 1
        sounds[f"Hit_{n}"] = finish(hit(rng_for(f"mixH{n}"), False, shift), -13.5)
        sounds[f"HitHeavy_{n}"] = finish(hit(rng_for(f"mixX{n}"), True, shift), -12)
        sounds[f"Swing_Light_{n}"] = finish(air(rng_for(f"mixL{n}"), False, ("samurai", "whoosh", "smash", "samurai")[i], (1.0, 1.0, 1.0, 1.12)[i]), -19)
        sounds[f"Swing_Heavy_{n}"] = finish(air(rng_for(f"mixV{n}"), True, ("smash", "gore", "samurai", "smash")[i], (1.0, 1.0, 0.95, 1.12)[i]), -16)
    for i, shift in enumerate(SHIFTS[:2]):
        sounds[f"Break_{i + 1}"] = finish(broken(rng_for(f"mixB{i}"), shift), -13)
    return sounds


def heard_pitch(x):
    """Half of what the ear gets (A-weighted) lies below this frequency."""
    f2 = np.fft.rfftfreq(len(x), 1 / SR) ** 2
    weight = f2 ** 2 / ((f2 + 20.6 ** 2) * np.sqrt((f2 + 107.7 ** 2) * (f2 + 737.9 ** 2)) * (f2 + 12194 ** 2) + 1e-9)
    heard = np.cumsum((np.abs(np.fft.rfft(x)) * weight) ** 2)
    return np.sqrt(f2[np.searchsorted(heard, 0.5 * heard[-1])])


def main():
    sounds = build()
    for name, x in sounds.items():
        write(OUT / f"{name}.wav", x)
        level = np.convolve(np.abs(x), np.ones(240) / 240, "same")
        print(f"{name:14s} {len(x) / SR:4.2f}s  peak {20 * np.log10(np.max(np.abs(x))):5.1f} dB  ear {loudness(x):6.1f} dBA  pitch heard {heard_pitch(x):5.0f} Hz"
              f"  -20 dB after {np.nonzero(level > 0.1 * level.max())[0].max() / SR:4.2f}s")
    sheet({name: x for name, x in sounds.items() if name.startswith(("Guard", "Parry", "Deflect"))}, OUT / "blades.png", True)
    print(len(sounds), "sounds written to", OUT)


if __name__ == "__main__":
    main()
