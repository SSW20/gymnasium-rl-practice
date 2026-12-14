"""Synthesizes every sound of the duel (no recordings, no downloads): python make_duel_sounds.py [out_dir]

Writes 48 kHz 16-bit WAVs (default RL_UNREAL/Saved/DuelAudio), then import_duel_sounds.py (inside the editor) turns them into
/Game/DuelPlay/Audio. Same seed per name, so a rerun gives the same files. Needs numpy only; with Pillow also sheet.png
(waveform + spectrogram of each sound, to look at what was made).

How the parts are made:
  blade   a struck bar: the bending modes of a free bar (f ~ (2n+1)^2) plus twisting modes, two blades slightly apart so they
          beat; high modes die first; a chatter of 2-4 micro impacts and a short scrape on top
  swing   white noise through a band that follows the blade's speed (vortex noise: pitch ~ speed), loudest at PEAK seconds
  body    a pitch-dropping sine (the thump) plus shaped noise
  wind    noise built in the frequency domain, so the loop has no seam
"""
import sys
import wave
import zlib
from pathlib import Path

import numpy as np

SR = 48000
SWING_PEAK = 0.16  # seconds into a swing file where the blade is fastest (DuelSound.cpp starts it that much before the hit window)


def rng_for(name):
    return np.random.default_rng(zlib.crc32(name.encode()))


def times(seconds):
    return np.arange(int(seconds * SR)) / SR


def shaped_noise(rng, seconds, mask, n=1024, hop=256):
    """White noise filtered by mask(f[Hz] column, t[s] row) -> gain, frame by frame."""
    size = int(seconds * SR)
    padded = size + 2 * n
    x = rng.standard_normal(padded)
    window = np.hanning(n + 1)[:n]
    frames = 1 + (padded - n) // hop
    index = np.arange(n)[None, :] + hop * np.arange(frames)[:, None]
    f = np.fft.rfftfreq(n, 1 / SR)
    t = (index[:, 0] + n / 2 - n) / SR
    spectrum = np.fft.rfft(x[index] * window, axis=1) * mask(f[None, :], t[:, None])
    y = np.fft.irfft(spectrum, n, axis=1) * window
    out = np.zeros(padded)
    np.add.at(out, index, y)
    return out[n:n + size] / 1.5


def band(f, centre, octaves):
    return np.exp(-0.5 * (np.log2(np.maximum(f, 1.0) / centre) / octaves) ** 2)


def bump(t, peak, rise, fall):
    return np.where(t < peak, np.exp(-0.5 * ((t - peak) / rise) ** 2), np.exp(-0.5 * ((t - peak) / fall) ** 2))


def reverb(rng, x, seconds, wet, dark=3000.0):
    """A short outdoor tail: decaying noise that gets darker, mixed under the dry sound."""
    ir = shaped_noise(rng, seconds, lambda f, t: 10 ** (-3 * np.clip(t, 0, None) / seconds) / (1 + (f / (dark / (1 + 3 * np.clip(t, 0, None) / seconds))) ** 2))
    ir[:int(0.012 * SR)] *= np.linspace(0, 1, int(0.012 * SR))
    ir /= np.sqrt(np.sum(ir ** 2)) + 1e-12
    size = len(x) + len(ir)
    tail = np.fft.irfft(np.fft.rfft(x, size) * np.fft.rfft(ir, size), size)
    return np.concatenate([x, np.zeros(len(ir))]) + wet * tail


def at(out, start, x, gain=1.0):
    i = int(start * SR)
    end = min(len(out), i + len(x))
    part = gain * x[:end - i]
    fade = len(part) // 5
    part[len(part) - fade:] *= np.cos(np.linspace(0, np.pi / 2, fade)) ** 2  # a decaying tone cut at 2-3 % clicks
    out[i:end] += part


def thump(seconds, high, low, drop, decay, attack=0.002):
    t = times(seconds)
    f = low + (high - low) * np.exp(-t / drop)
    return np.sin(2 * np.pi * np.cumsum(f) / SR) * np.exp(-t / decay) * np.minimum(1, t / attack)


def blade(rng, seconds, ring, bright=1.0, pitch=1.0, damp_low=0.0):
    """Two struck blades. ring: seconds the middle modes take to fall 60 dB; bright: weight of the high modes."""
    t = times(seconds)
    out = np.zeros(len(t))
    for which in range(2):
        base = pitch * (172 if which == 0 else 187) * rng.uniform(0.97, 1.03)
        bending = base * ((2 * np.arange(1, 16) + 1) / 3.011) ** 2
        twisting = pitch * (1130 if which == 0 else 1245) * rng.uniform(0.97, 1.03) * np.arange(1, 11)
        for f, weight in [(f, 1.0) for f in bending] + [(f, 0.5) for f in twisting]:
            f *= rng.uniform(0.99, 1.01)
            if f > 17000:
                continue
            level = weight * rng.uniform(0.45, 1.0) * band(f, 3400 * bright ** 0.5, 1.15) * (bright if f > 5000 else 1.0)
            if f < 900:
                level *= 1 - damp_low
            t60 = ring * rng.uniform(0.7, 1.25) / (1 + (f / 4200) ** 1.4) * (1.5 if f < 2500 else 1.0)
            # Each mode is a close pair (a blade is not symmetric), which makes the ring shimmer.
            split = rng.uniform(0.6, 3.5)
            phase = rng.uniform(0, 2 * np.pi, 2)
            out += level * np.exp(-6.9 * t / t60) * (np.sin(2 * np.pi * f * t + phase[0]) + 0.6 * np.sin(2 * np.pi * (f + split) * t + phase[1]))
    out *= np.minimum(1, t / 0.0004)
    return out / (np.max(np.abs(out)) + 1e-12)


def clash(rng, seconds, ring, bright, weight, chatter, scrape, pitch=1.0, damp_low=0.0):
    """Steel on steel: the first contact, the blades chattering on each other, a scrape as they slide, the arms' weight."""
    out = np.zeros(int(seconds * SR))
    when, gain = 0.0, 1.0
    for _ in range(chatter):
        at(out, when, blade(rng, seconds - when, ring, bright, pitch * rng.uniform(0.985, 1.015), damp_low), gain)
        tick = shaped_noise(rng, 0.02, lambda f, t: band(f, 6500, 0.9) * np.exp(-np.clip(t, 0, None) / 0.0025), n=128, hop=32)
        at(out, when, tick, 1.6 * gain)
        when += rng.uniform(0.009, 0.024)
        gain *= rng.uniform(0.35, 0.6)
    if scrape > 0:
        centre = rng.uniform(3600, 4700)
        slide = shaped_noise(rng, 0.30, lambda f, t: (band(f, centre * (1 + 1.2 * np.clip(t, 0, 0.3)), 0.28) + 0.6 * band(f, 2.1 * centre, 0.22)) * bump(t, 0.05, 0.025, 0.07))
        # Grit: the edge catches and slips.
        grit = 0.55 + 0.45 * np.sign(np.sin(2 * np.pi * np.cumsum(rng.uniform(140, 330, len(slide))) / SR))
        at(out, 0.012, slide * grit, scrape)
    at(out, 0.0, thump(0.16, 210, 95, 0.02, 0.035), weight)
    return np.tanh(1.35 * out)


def swing(rng, low, high, rise, fall, whistle, body, tail=0.0):
    peak = SWING_PEAK
    def mask(f, t):
        speed = bump(t, peak, rise, fall)
        centre = low + (high - low) * speed
        return speed ** 1.6 * (band(f, centre, 0.55) + whistle * band(f, centre * 1.9, 0.10) + body * band(f, centre * 0.33, 0.6))
    x = shaped_noise(rng, peak + 3.2 * fall + 0.03, mask, n=512, hop=128)
    # Turbulence: the rush is not smooth.
    size = len(x)
    flutter = np.interp(np.arange(size), np.arange(0, size + 600, 600), 1 + 0.28 * rng.standard_normal(size // 600 + 2))
    return reverb(rng, x * np.clip(flutter, 0.3, 1.8), 0.35, 0.16) if tail == 0 else reverb(rng, x * np.clip(flutter, 0.3, 1.8), 0.6, tail)


def grains(rng, seconds, centre, octaves, count, length, envelope):
    out = np.zeros(int(seconds * SR))
    for _ in range(count):
        when = rng.uniform(0, seconds * 0.9)
        size = rng.uniform(0.5, 1.5) * length
        f0 = centre * 2 ** rng.normal(0, octaves)
        g = shaped_noise(rng, size * 4, lambda f, t: band(f, f0, 0.35) * np.exp(-np.clip(t, 0, None) / size), n=256, hop=64)
        at(out, when, g, envelope(when) * rng.uniform(0.3, 1))
    return out


def cloth(rng, seconds, centre, peak, rise, fall):
    x = shaped_noise(rng, seconds, lambda f, t: (band(f, centre, 0.9) + 0.35 * band(f, centre * 3.2, 0.6)) * bump(t, peak, rise, fall))
    size = len(x)
    flap = np.interp(np.arange(size), np.arange(0, size + 1700, 1700), rng.uniform(0.25, 1.3, size // 1700 + 2))
    return x * flap


def cut(rng, heavy):
    out = np.zeros(int(0.55 * SR))
    slice_ = shaped_noise(rng, 0.16, lambda f, t: band(f, 1500 + 5200 * np.exp(-np.clip(t, 0, None) / 0.03), 0.5) * np.exp(-np.clip(t, 0, None) / (0.045 if heavy else 0.03)), n=256, hop=64)
    at(out, 0.0, slice_, 1.5)
    at(out, 0.004, thump(0.3, 190, 52 if heavy else 66, 0.03, 0.085 if heavy else 0.055), 1.25 if heavy else 0.95)
    flesh = shaped_noise(rng, 0.2, lambda f, t: band(f, 620, 0.8) * np.exp(-np.clip(t - 0.006, 0, None) / 0.04))
    at(out, 0.0, flesh, 1.9)
    at(out, 0.02, grains(rng, 0.22, 950, 0.45, 34 if heavy else 20, 0.006, lambda t: np.exp(-t / 0.07)), 1.4)
    return reverb(rng, np.tanh(1.8 * out), 0.4, 0.14)


def step(rng, weight=1.0):
    out = np.zeros(int(0.22 * SR))
    at(out, 0.0, thump(0.12, 120, rng.uniform(62, 80), 0.012, 0.022), 0.55 * weight)
    at(out, 0.0, shaped_noise(rng, 0.1, lambda f, t: band(f, 380, 0.8) * np.exp(-np.clip(t, 0, None) / 0.018), n=512, hop=128), 1.5)
    at(out, 0.0, shaped_noise(rng, 0.08, lambda f, t: band(f, 1500, 0.7) * np.exp(-np.clip(t, 0, None) / 0.009), n=256, hop=64), 0.9)
    roll = rng.uniform(0.04, 0.07)
    at(out, 0.004, grains(rng, 0.14, 2400, 0.45, 60, 0.003, lambda t: bump(np.array(t), roll, 0.03, 0.035)), 1.1)
    return out


def drum(rng, pitch, seconds, hard):
    t = times(seconds)
    out = np.zeros(len(t))
    for ratio, level, decay in [(1, 1.0, 0.38), (1.59, 0.7, 0.24), (2.14, 0.5, 0.18), (2.65, 0.36, 0.13), (3.16, 0.25, 0.1), (4.06, 0.16, 0.07)]:
        f = pitch * ratio * (1 + 0.5 * hard * np.exp(-t / 0.022))
        out += level * np.sin(2 * np.pi * np.cumsum(f) / SR) * np.exp(-t / decay)
    out *= np.minimum(1, t / 0.0015)
    slap = shaped_noise(rng, 0.08, lambda f, t: (band(f, 900, 0.9) + 0.4 * band(f, 3000, 0.7)) * np.exp(-np.clip(t, 0, None) / 0.012), n=256, hop=64)
    at(out, 0.0, slap, 2.2 * hard)
    return np.tanh(1.9 * out)


def bell(rng, pitch, seconds):
    t = times(seconds)
    out = np.zeros(len(t))
    for ratio, level, decay in [(0.5, 0.35, 2.4), (1, 1.0, 1.9), (1.19, 0.4, 1.3), (2.0, 0.5, 0.95), (2.74, 0.42, 0.7), (3.76, 0.3, 0.45), (5.4, 0.2, 0.26), (8.1, 0.1, 0.12)]:
        beat = rng.uniform(0.5, 1.3)
        out += level * np.exp(-t / decay) * (np.sin(2 * np.pi * pitch * ratio * t) + 0.7 * np.sin(2 * np.pi * (pitch * ratio + beat) * t))
    return out * np.minimum(1, t / 0.002) / 2.5


def wind(rng, seconds):
    size = int(seconds * SR)
    f = np.fft.rfftfreq(size, 1 / SR)
    t = np.arange(size) / size
    def slow(depth, harmonics):
        return 1 + depth * sum(np.sin(2 * np.pi * (h * t + rng.uniform())) / len(harmonics) for h in harmonics)
    out = np.zeros((size, 2))
    for centre, octaves, level, depth in [(170, 0.9, 1.0, 0.5), (420, 0.6, 0.5, 0.95), (900, 0.45, 0.16, 1.25), (2600, 0.7, 0.035, 1.3)]:
        gust = np.clip(slow(depth, (2, 3, 5, 7)), 0.05, None)
        for side in range(2):
            x = np.fft.irfft(band(f, centre, octaves) * np.exp(2j * np.pi * rng.uniform(size=len(f))), size)
            out[:, side] += level * x / np.std(x) * gust * np.clip(slow(0.25, (1, 4)), 0.1, None)
    return out


def build():
    sounds = {}
    def add(name, peak_db, make):
        x = np.asarray(make(rng_for(name)), float)
        size = len(x)
        f = np.fft.rfftfreq(2 * size, 1 / SR)
        gain = 1 / np.sqrt(1 + (28 / np.maximum(f, 1e-3)) ** 6)
        if name != "Amb_Wind":  # the wind is built without anything below its bands and must stay a loop
            x = np.fft.irfft(np.fft.rfft(x, 2 * size) * gain, 2 * size)[:size]
        if name != "Amb_Wind":
            # Cut the silent end, fade the last 20 ms.
            level = np.abs(x) > 10 ** (-62 / 20) * np.max(np.abs(x))
            x = x[:min(len(x), int(np.max(np.nonzero(level)[0])) + int(0.03 * SR))]
            fade = int(0.02 * SR)
            x[-fade:] *= np.linspace(1, 0, fade)
        sounds[name] = x / np.max(np.abs(x)) * 10 ** (peak_db / 20)

    for i in range(4):
        add(f"Swing_Light_{i + 1}", -6, lambda r: swing(r, 420, r.uniform(1500, 1900), 0.045, r.uniform(0.05, 0.065), 0.5, 0.35))
        add(f"Swing_Heavy_{i + 1}", -4, lambda r: swing(r, 240, r.uniform(950, 1250), 0.06, r.uniform(0.08, 0.10), 0.35, 0.8, 0.2))
        add(f"Guard_{i + 1}", -4, lambda r: reverb(r, clash(r, 0.42, r.uniform(0.16, 0.22), 0.75, 0.9, 2, 0.45, r.uniform(0.82, 0.95), 0.2), 0.45, 0.10))
        add(f"Parry_{i + 1}", -2, lambda r: reverb(r, clash(r, 1.15, r.uniform(0.85, 1.1), 1.35, 0.45, 3, 0.3, r.uniform(1.0, 1.14)), 0.8, 0.14, 5000))
        add(f"Hit_{i + 1}", -3, lambda r: cut(r, False))
        add(f"HitHeavy_{i + 1}", -2, lambda r: cut(r, True))
    for i in range(2):
        def deflect(r):
            out = np.zeros(int(1.9 * SR))
            at(out, 0.0, clash(r, 1.9, r.uniform(1.6, 1.9), 1.5, 0.6, 4, 0.5, r.uniform(0.92, 1.0)), 1.0)
            at(out, 0.0, thump(0.9, 130, 41, 0.05, 0.26), 0.95)
            at(out, 0.0, shaped_noise(r, 0.3, lambda f, t: band(f, 240, 1.0) * np.exp(-np.clip(t, 0, None) / 0.05)), 0.9)
            return reverb(r, np.tanh(1.1 * out), 1.3, 0.2, 5000)
        add(f"Deflect_{i + 1}", -1, deflect)
        def broken(r):
            out = np.zeros(int(0.9 * SR))
            at(out, 0.0, thump(0.6, 210, 62, 0.04, 0.11), 0.9)
            at(out, 0.0, shaped_noise(r, 0.25, lambda f, t: (band(f, 520, 0.9) + 0.5 * band(f, 1900, 0.8)) * np.exp(-np.clip(t, 0, None) / 0.035), n=512, hop=128), 2.2)
            when = 0.0
            for k in range(6):  # the sword rattles in a hand that lost its grip
                at(out, when, blade(r, 0.3, 0.16, 0.8, r.uniform(0.8, 1.1)), 0.95 * 0.78 ** k)
                when += r.uniform(0.022, 0.05)
            return reverb(r, np.tanh(1.4 * out), 0.8, 0.18)
        add(f"Break_{i + 1}", -2, broken)
        def fall(r):
            out = np.zeros(int(1.0 * SR))
            for when, level in [(0.0, 1.0), (r.uniform(0.09, 0.13), 0.65), (r.uniform(0.24, 0.32), 0.3)]:
                at(out, when, thump(0.3, 105, 46, 0.02, 0.07), level)
                at(out, when, shaped_noise(r, 0.2, lambda f, t: band(f, 380, 0.9) * np.exp(-np.clip(t, 0, None) / 0.035)), 1.2 * level)
            at(out, 0.0, cloth(r, 0.6, 700, 0.06, 0.04, 0.16), 0.5)
            at(out, 0.14, blade(r, 0.4, 0.2, 0.7, 0.9), 0.14)
            at(out, 0.23, blade(r, 0.35, 0.16, 0.7, 0.95), 0.08)
            return reverb(r, np.tanh(1.3 * out), 0.5, 0.12)
        add(f"Fall_{i + 1}", -3, fall)
        def raise_(r):
            out = np.zeros(int(0.4 * SR))
            at(out, 0.0, cloth(r, 0.3, 900, 0.06, 0.03, 0.06), 0.55)
            at(out, 0.045, blade(r, 0.2, 0.07, 1.0, 1.3), 0.4)
            at(out, 0.062, blade(r, 0.2, 0.05, 1.0, 1.5), 0.25)
            return out
        add(f"Guard_Raise_{i + 1}", -12, raise_)
    for i in range(3):
        def dodge(r):
            out = np.zeros(int(0.6 * SR))
            at(out, 0.0, step(r, 1.2), 0.8)
            at(out, 0.0, cloth(r, 0.55, 760, 0.11, 0.05, 0.11), 1.3)
            at(out, 0.02, shaped_noise(r, 0.4, lambda f, t: band(f, 1900, 0.7) * bump(t, 0.10, 0.05, 0.09)), 0.35)
            return out
        add(f"Dodge_{i + 1}", -8, dodge)
    for i in range(6):
        add(f"Step_{i + 1}", -8, step)
    def sheath(r):
        out = np.zeros(int(1.0 * SR))
        slide = shaped_noise(r, 0.62, lambda f, t: (band(f, 2300 + 3600 * np.clip(t, 0, 0.6) / 0.6, 0.22) + 0.5 * band(f, 5200 + 2500 * np.clip(t, 0, 0.6), 0.2)) * bump(t, 0.36, 0.16, 0.07))
        at(out, 0.0, slide, 1.0)
        at(out, 0.50, blade(r, 0.3, 0.09, 0.9, 1.1), 0.75)
        at(out, 0.50, thump(0.1, 420, 210, 0.008, 0.018), 0.8)
        return reverb(r, out, 0.5, 0.12)
    add("Sheath", -8, sheath)
    def start(r):
        out = np.zeros(int(2.6 * SR))
        at(out, 0.0, drum(r, 78, 1.6, 1.0))
        at(out, 0.42, drum(r, 78, 1.8, 1.0), 0.6)
        return reverb(r, out, 1.6, 0.22, 1800)
    add("Round_Start", -3, start)
    def win(r):
        out = np.zeros(int(4.5 * SR))
        at(out, 0.0, drum(r, 74, 2.0, 1.0))
        at(out, 0.10, bell(r, 392, 4.3), 0.55)
        return reverb(r, out, 2.0, 0.2, 2500)
    add("Round_Win", -3, win)
    def lose(r):
        out = np.zeros(int(4.5 * SR))
        at(out, 0.0, drum(r, 60, 2.2, 0.8))
        at(out, 0.75, drum(r, 60, 2.2, 0.6), 0.55)
        at(out, 0.05, bell(r, 196, 4.3), 0.9)
        return reverb(r, out, 2.2, 0.25, 1500)
    add("Round_Lose", -3, lose)
    add("Amb_Wind", -9, lambda r: wind(r, 24))
    # The variants of a family are equally loud to the ear, not only equally high.
    families = {}
    for name in sounds:
        families.setdefault(name.rstrip("0123456789"), []).append(name)
    for names in families.values():
        levels = {name: loudness(sounds[name]) for name in names}
        for name in names:
            gain = 10 ** ((np.mean(list(levels.values())) - levels[name]) / 20)
            sounds[name] = sounds[name] * min(gain, 0.98 / np.max(np.abs(sounds[name])))
    return sounds


def loudness(x):
    """dB of the loudest 1/8 s, A-weighted."""
    x = x if x.ndim == 1 else x.mean(axis=1)
    f2 = np.fft.rfftfreq(2 * len(x), 1 / SR) ** 2
    weight = 1.2589 * 12194 ** 2 * f2 ** 2 / ((f2 + 20.6 ** 2) * np.sqrt((f2 + 107.7 ** 2) * (f2 + 737.9 ** 2)) * (f2 + 12194 ** 2) + 1e-9)
    y = np.fft.irfft(np.fft.rfft(x, 2 * len(x)) * weight)[:len(x)]
    n = SR // 8
    c = np.cumsum(np.concatenate([np.zeros(n), y ** 2]))
    return 10 * np.log10(np.max(c[n:] - c[:-n]) / n + 1e-12)


def write(path, x):
    data = (np.clip(x, -1, 1) * 32767).astype("<i2")
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1 if x.ndim == 1 else x.shape[1])
        out.setsampwidth(2)
        out.setframerate(SR)
        out.writeframes(data.tobytes())


def sheet(sounds, path, every=False):
    """Waveform over log-frequency spectrogram, one cell per sound (every: not only the first variant of each family)."""
    from PIL import Image, ImageDraw
    names = [n for n in sounds if every or not n[-1].isdigit() or n.endswith("_1")]
    w, h, cols = 300, 210, 5
    image = Image.new("RGB", (cols * w, (len(names) + cols - 1) // cols * h), "white")
    draw = ImageDraw.Draw(image)
    for k, name in enumerate(names):
        x = sounds[name] if sounds[name].ndim == 1 else sounds[name][:, 0]
        ox, oy = k % cols * w, k // cols * h
        draw.text((ox + 4, oy + 2), f"{name}  {len(x) / SR:.2f}s", fill="black")
        bins = np.array_split(np.abs(x), w - 10)
        for i, b in enumerate(bins):
            a = int(24 * b.max())
            draw.line([(ox + 5 + i, oy + 40 - a), (ox + 5 + i, oy + 40 + a)], fill=(40, 90, 170))
        n = 1024
        hop = max(1, (len(x) - 1) // (w - 10))
        padded = np.pad(x, (n // 2, n))
        frames = np.stack([padded[i * hop:i * hop + n] * np.hanning(n) for i in range(w - 10)])
        power = 20 * np.log10(np.abs(np.fft.rfft(frames, axis=1)) / n + 1e-9)
        rows = np.geomspace(18000, 40, h - 75)
        picked = power[:, np.clip((rows * n / SR).astype(int), 0, n // 2)].T
        shade = np.clip((picked - picked.max() + 70) / 70, 0, 1)
        rgb = np.stack([255 * shade ** 0.6, 255 * shade ** 1.5, 255 * (0.25 + 0.5 * shade) * (shade > 0)], axis=2).astype(np.uint8)
        image.paste(Image.fromarray(rgb), (ox + 5, oy + 70))
    image.save(path)


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "Saved" / "DuelAudio"
    out.mkdir(parents=True, exist_ok=True)
    sounds = build()
    f_all = None
    for name, x in sounds.items():
        write(out / f"{name}.wav", x)
        mono = x if x.ndim == 1 else x.mean(axis=1)
        spectrum = np.abs(np.fft.rfft(mono)) ** 2
        f_all = np.fft.rfftfreq(len(mono), 1 / SR)
        centroid = np.sum(f_all * spectrum) / np.sum(spectrum)
        print(f"{name:16s} {len(mono) / SR:5.2f}s peak {20 * np.log10(np.max(np.abs(x))):6.1f} dB  rms {20 * np.log10(np.sqrt(np.mean(mono ** 2))):6.1f} dB"
              f"  ear {loudness(x):6.1f} dBA  peak at {np.argmax(np.abs(mono)) / SR:5.3f}s  centroid {centroid:6.0f} Hz")
    print(len(sounds), "sounds in", out)
    try:
        sheet(sounds, out / "sheet.png")
    except ImportError:
        pass


if __name__ == "__main__":
    main()
