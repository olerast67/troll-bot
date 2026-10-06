#!/usr/bin/env python3
"""Troll Bot — synthesises every wav-backed Sound into data/sounds/ (16 kHz, mono, 16-bit PCM).

Standard library only (wave, math, random, struct, os). Deterministic: every sound seeds its
own random generator from its name, so the same files come out on every machine. Each file
is under 2 s, normalised to -3 dBFS, with short fades so nothing clicks.

The firmware plays /sounds/<name>.wav when it exists (PCM 16-bit mono, ideally 16 kHz) and
falls back to a buzzer imitation otherwise. Drop your own recordings with the same names into
data/sounds/ to replace any of these; then `pio run -t uploadfs`.

Run from anywhere:  python tools/gen_sounds.py
"""
import math
import os
import random
import struct
import wave

RATE = 16000
PEAK = 10 ** (-3 / 20)          # -3 dBFS
MAX_SECONDS = 2.0
TWO_PI = 2.0 * math.pi
OUT_DIR = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "sounds"))

rng = random.Random(0)


# ---------------------------------------------------------------- building blocks

def samples(sec):
    return int(round(sec * RATE))


def zeros(sec):
    return [0.0] * samples(sec)


def ramp(points):
    """Piecewise-linear function of time from [(t, value), ...], flat outside the range."""
    def f(t):
        if t <= points[0][0]:
            return points[0][1]
        for (t0, v0), (t1, v1) in zip(points, points[1:]):
            if t <= t1:
                return v1 if t1 <= t0 else v0 + (v1 - v0) * (t - t0) / (t1 - t0)
        return points[-1][1]
    return f


def envelope(n, attack, release, sustain=1.0, decay=0.0):
    """Attack 0→1, decay 1→sustain, hold, release →0. Times in seconds, n samples out."""
    a, d, r = samples(attack), samples(decay), samples(release)
    out = [sustain] * n
    for i in range(min(a, n)):
        out[i] = i / max(1, a)
    for i in range(a, min(a + d, n)):
        out[i] = 1.0 + (sustain - 1.0) * (i - a) / max(1, d)
    for i in range(max(0, n - r), n):
        out[i] *= (n - i) / max(1, r)
    return out


def mul(x, env):
    return [a * b for a, b in zip(x, env)]


def gain(x, g):
    return [g * v for v in x]


def concat(*parts):
    out = []
    for p in parts:
        out.extend(p)
    return out


def mix(base, extra, at=0.0, g=1.0):
    """Adds `extra` into `base` starting at `at` seconds, growing the result if needed."""
    start = samples(at)
    out = list(base)
    need = start + len(extra)
    if need > len(out):
        out.extend([0.0] * (need - len(out)))
    for i, v in enumerate(extra):
        out[start + i] += g * v
    return out


def lowpass(x, cutoff, passes=1):
    a = math.exp(-TWO_PI * cutoff / RATE)
    for _ in range(passes):
        y = 0.0
        out = []
        for v in x:
            y = a * y + (1.0 - a) * v
            out.append(y)
        x = out
    return x


def highpass(x, cutoff):
    return [v - l for v, l in zip(x, lowpass(x, cutoff))]


def noise(sec):
    return [rng.uniform(-1.0, 1.0) for _ in range(samples(sec))]


def tremolo(x, rate, depth):
    return [v * (1.0 - depth * (0.5 + 0.5 * math.sin(TWO_PI * rate * i / RATE))) for i, v in enumerate(x)]


def peak_norm(x, peak=1.0):
    m = max((abs(v) for v in x), default=0.0)
    return x if m == 0 else [v * peak / m for v in x]


def _vibrato_at(vib, t):
    if vib is None:
        return 0.0, 0.0
    return vib(t) if callable(vib) else vib


def tone(sec, f0_at, harmonics, vib=None, max_hz=7400.0, block=16):
    """Additive oscillator with a gliding fundamental. harmonics = [(k, amp), ...].
    vib = (rate, depth) or t -> (rate, depth). Harmonics above max_hz are dropped."""
    n = samples(sec)
    out = [0.0] * n
    phase = 0.0
    lfo = 0.0
    active = []
    for i in range(n):
        t = i / RATE
        f = f0_at(t)
        rate, depth = _vibrato_at(vib, t)
        lfo += TWO_PI * rate / RATE
        f *= 1.0 + depth * math.sin(lfo)
        if i % block == 0:
            active = [(k, a) for k, a in harmonics if k * f < max_hz]
        phase = (phase + TWO_PI * f / RATE) % TWO_PI
        out[i] = sum(a * math.sin(k * phase) for k, a in active)
    return out


def formant_gain(f, formants):
    """Sum of resonances [(centre Hz, bandwidth Hz, amp), ...] at frequency f."""
    return sum(a / (1.0 + ((f - fc) / bw) ** 2) for fc, bw, a in formants)


def voice(sec, f0_at, formants, vib=None, breath=0.0, roll=0.5, max_hz=5000.0, block=32):
    """A voiced 'vowel': harmonics of a gliding f0 shaped by formant resonances, plus breath."""
    n = samples(sec)
    out = [0.0] * n
    phase = 0.0
    lfo = 0.0
    weights = []
    for i in range(n):
        t = i / RATE
        f = f0_at(t)
        rate, depth = _vibrato_at(vib, t)
        lfo += TWO_PI * rate / RATE
        f *= 1.0 + depth * math.sin(lfo)
        if i % block == 0:
            nh = max(1, min(40, int(max_hz / f)))
            weights = [formant_gain(k * f, formants) / (k ** roll) for k in range(1, nh + 1)]
        phase = (phase + TWO_PI * f / RATE) % TWO_PI
        out[i] = sum(w * math.sin((k + 1) * phase) for k, w in enumerate(weights))
    out = peak_norm(out)
    if breath > 0:
        out = mix(out, lowpass(noise(sec), 2500), g=breath)
    return out


def bell(sec, f, partials):
    """Struck bell: partials = [(ratio, amp, decay seconds), ...]."""
    n = samples(sec)
    out = [0.0] * n
    for ratio, amp, tau in partials:
        w = TWO_PI * f * ratio / RATE
        if f * ratio >= RATE / 2:
            continue
        for i in range(n):
            out[i] += amp * math.exp(-i / (tau * RATE)) * math.sin(w * i)
    return out


def burst(h_len, voiced, h_gain=0.5, h_cut=1200):
    """A consonant-ish noise onset followed by a voiced part (the 'h' in 'ha')."""
    h = mul(highpass(noise(h_len), h_cut), envelope(samples(h_len), 0.002, h_len * 0.6))
    return concat(gain(h, h_gain), voiced)


# ---------------------------------------------------------------- the sounds

A_FORMANTS = [(750, 100, 1.0), (1200, 140, 0.8), (2500, 200, 0.3)]     # "a"
E_FORMANTS = [(450, 90, 1.0), (1900, 150, 0.7), (2600, 200, 0.35)]     # "e"
I_FORMANTS = [(300, 70, 1.0), (2300, 180, 0.6), (3000, 220, 0.35)]     # "i"
O_FORMANTS = [(500, 100, 1.0), (900, 130, 0.8), (2400, 220, 0.2)]      # "o"


def gen_scream():
    """FM sweep with growing vibrato and a breathy noise layer."""
    dur = 1.3
    f0 = ramp([(0.0, 720), (0.12, 1150), (0.75, 1250), (1.05, 900), (dur, 560)])
    vib = lambda t: (5.0 + 5.0 * t / dur, 0.025 + 0.045 * t / dur)
    body = tone(dur, f0, [(k, 1.0 / k) for k in range(1, 7)], vib=vib, max_hz=7200)
    breath = highpass(noise(dur), 1800)
    x = mix(body, breath, g=0.25)
    return mul(x, envelope(len(x), 0.02, 0.28))


def gen_hehe():
    """Three short pitched 'he' bursts, each a touch lower."""
    parts = []
    for i, f0 in enumerate((215, 200, 188)):
        v = voice(0.115, lambda t, f=f0: f * (1 - 0.12 * t), E_FORMANTS, vib=(6.0, 0.02), breath=0.08)
        v = mul(v, envelope(len(v), 0.012, 0.05, sustain=0.85, decay=0.03))
        parts.append(burst(0.035, v, h_gain=0.55))
        if i < 2:
            parts.append(zeros(0.08))
    return concat(*parts)


def gen_evil_laugh():
    """Six descending 'ha' bursts with a vibrato that grows wilder, the last one drawn out."""
    parts = []
    f0s = (205, 192, 180, 166, 152, 138)
    for i, f0 in enumerate(f0s):
        last = i == len(f0s) - 1
        dur = 0.30 if last else 0.15
        vib = (4.5 + 0.9 * i, 0.015 + 0.014 * i)
        v = voice(dur, lambda t, f=f0: f * (1 - 0.08 * t), A_FORMANTS, vib=vib, breath=0.06)
        v = mul(v, envelope(len(v), 0.015, 0.12 if last else 0.05, sustain=0.8, decay=0.04))
        parts.append(burst(0.03, v, h_gain=0.5, h_cut=1000))
        if not last:
            parts.append(zeros(0.07))
    return concat(*parts)


def gen_snort():
    """A low-passed noise burst with a 38 Hz rattle, plus a small after-puff."""
    n = tremolo(lowpass(noise(0.32), 650, passes=2), 38, 0.75)
    n = mul(n, envelope(len(n), 0.012, 0.16, sustain=0.7, decay=0.08))
    tail = mul(lowpass(noise(0.12), 500, passes=2), envelope(samples(0.12), 0.01, 0.08))
    return concat(n, zeros(0.05), gain(tail, 0.45))


def gen_sigh():
    """Breath noise swelling and fading under a slowly falling tone."""
    dur = 1.4
    breath = mul(lowpass(noise(dur), 1400, passes=2), envelope(samples(dur), 0.25, 0.7, sustain=0.9, decay=0.15))
    v = tone(dur, ramp([(0, 520), (0.3, 480), (dur, 250)]), [(1, 1.0), (2, 0.4), (3, 0.15)], vib=(4.5, 0.015))
    v = mul(v, envelope(len(v), 0.3, 0.8))
    return mix(breath, v, g=0.45)


def gen_yawn():
    """A long vowel that rises, hangs and sinks, drifting from 'a' towards 'o'."""
    dur = 1.6
    f0 = ramp([(0, 165), (0.5, 250), (0.8, 235), (dur, 135)])
    a = voice(dur, f0, A_FORMANTS, vib=(4.0, 0.03), breath=0.15)
    o = voice(dur, f0, O_FORMANTS, vib=(4.0, 0.03), breath=0.15)
    blend = [x * (1 - i / len(a)) + y * (i / len(a)) for i, (x, y) in enumerate(zip(a, o))]
    return mul(blend, envelope(len(blend), 0.18, 0.55, sustain=0.85, decay=0.3))


def gen_growl():
    """Low wobbling sawtooth with a fast amplitude tremolo."""
    dur = 1.0
    f0 = lambda t: 62.0 * (1 + 0.06 * math.sin(TWO_PI * 1.7 * t) + 0.03 * math.sin(TWO_PI * 5.3 * t))
    saw = tone(dur, f0, [(k, 1.0 / k) for k in range(1, 14)])
    saw = tremolo(lowpass(saw, 1600), 23, 0.65)
    return mul(saw, envelope(len(saw), 0.05, 0.22, sustain=0.9, decay=0.2))


def gen_notification():
    """Two clean bells, the second a little higher: a phone that is not yours."""
    partials = [(1.0, 1.0, 0.28), (2.0, 0.35, 0.16), (2.76, 0.2, 0.11), (4.07, 0.08, 0.07)]
    b1 = bell(0.6, 1568.0, partials)
    b2 = bell(0.55, 2093.0, partials)
    return mix(b1, b2, at=0.17, g=0.9)


def gen_sad_trombone():
    """Four descending glides with brassy harmonics, the last one sagging with a 'wah'."""
    brass = [(k, 1.0 / (k ** 0.8)) for k in range(1, 11)]
    notes = [(233.1, 0.32, 1), (220.0, 0.32, 1), (207.7, 0.32, 1), (196.0, 0.78, 4)]
    parts = []
    for i, (f, dur, semis) in enumerate(notes):
        last = i == len(notes) - 1
        curve = 1.6 if semis > 1 else 1.0
        f0 = lambda t, f=f, d=dur, s=semis, c=curve: f * 2 ** (-s * (t / d) ** c / 12)
        x = tone(dur, f0, brass, vib=(5.5, 0.012 if last else 0.006))
        if last:
            x = tremolo(x, 6.0, 0.35)
        x = lowpass(x, 3200)
        x = mul(x, envelope(len(x), 0.03, 0.28 if last else 0.05, sustain=0.9, decay=0.05))
        parts.append(x)
        if not last:
            parts.append(zeros(0.05))
    return concat(*parts)


def gen_fart():
    """Low pulses at a randomly wandering period, low-passed, sagging towards the end."""
    dur = 0.8
    n = samples(dur)
    out = [0.0] * n
    t = 0.0
    period = 0.017
    blip = samples(0.012)
    while t < dur:
        period = min(0.026, max(0.012, period + rng.uniform(-0.0025, 0.0025)))
        start = samples(t)
        amp = rng.uniform(0.7, 1.0)
        for i in range(blip):
            if start + i >= n:
                break
            tt = i / RATE
            out[start + i] += amp * math.sin(TWO_PI * 95 * tt) * math.exp(-tt / 0.0045)
        t += period
    out = lowpass(out, 900, passes=2)
    out = mix(out, lowpass(noise(dur), 400), g=0.08)
    return mul(out, envelope(n, 0.02, 0.25, sustain=0.55, decay=0.5))


def gen_static():
    """Radio static: gated white noise bursts of random length and level, with crackle."""
    dur = 1.0
    n = samples(dur)
    gate = [0.0] * n
    i = 0
    while i < n:
        length = samples(rng.uniform(0.025, 0.12))
        level = rng.uniform(0.3, 1.0)
        for j in range(i, min(n, i + length)):
            gate[j] = level
        i += length + samples(rng.uniform(0.015, 0.09))
    x = mul(noise(dur), gate)
    for _ in range(45):
        p = rng.randrange(0, n - 40)
        a = rng.uniform(0.6, 1.0) * rng.choice((-1, 1))
        for j in range(30):
            x[p + j] += a * math.exp(-j / 6.0)
    return highpass(x, 400)


def gen_bla_bla():
    """Six alternating 'a' / 'i' bursts on a wobbling pitch: mocking speech."""
    parts = []
    for i in range(6):
        formants = A_FORMANTS if i % 2 == 0 else I_FORMANTS
        f0 = 225 * rng.uniform(0.92, 1.08)
        v = voice(0.11, lambda t, f=f0: f * (1 + 0.06 * math.sin(TWO_PI * 4 * t)), formants, vib=(7, 0.02), breath=0.05)
        v = mul(v, envelope(len(v), 0.012, 0.04, sustain=0.85, decay=0.03))
        parts.append(v)
        if i < 5:
            parts.append(zeros(0.055))
    return concat(*parts)


def gen_meow():
    """A pitch arc with two harmonics and a soft closed-mouth onset."""
    dur = 0.9
    f0 = ramp([(0, 520), (0.3, 820), (0.55, 700), (dur, 400)])
    v = tone(dur, f0, [(1, 1.0), (2, 0.5)], vib=(6.5, 0.02))
    v = mul(v, envelope(len(v), 0.06, 0.35, sustain=0.9, decay=0.25))
    m = mul(tone(0.07, lambda t: 520.0, [(1, 1.0)]), envelope(samples(0.07), 0.03, 0.03))
    return mix(gain(m, 0.35), v, at=0.05)


def gen_jingle():
    """Sleigh bells: 'Jingle bells, jingle bells, jingle all the way' as struck bells with a
    shaker of filtered noise under every note, under two seconds."""
    notes = [(1319, 0.12), (1319, 0.12), (1319, 0.24), (1319, 0.12), (1319, 0.12), (1319, 0.24),
             (1319, 0.12), (1568, 0.12), (1047, 0.16), (1175, 0.10), (1319, 0.30)]
    out = []
    t = 0.0
    for f, d in notes:
        b = bell(d + 0.15, f, [(1.0, 1.0, 0.25), (2.76, 0.35, 0.12), (5.4, 0.12, 0.06)])
        shake = mul(highpass(noise(0.06), 4000), envelope(samples(0.06), 0.004, 0.04))
        out = mix(out, mix(b, gain(shake, 0.25)), at=t)
        t += d
    return gain(out, 0.9)


SOUNDS = {
    "scream": gen_scream,
    "hehe": gen_hehe,
    "evil_laugh": gen_evil_laugh,
    "snort": gen_snort,
    "sigh": gen_sigh,
    "yawn": gen_yawn,
    "growl": gen_growl,
    "notification": gen_notification,
    "sad_trombone": gen_sad_trombone,
    "fart": gen_fart,
    "static": gen_static,
    "bla_bla": gen_bla_bla,
    "meow": gen_meow,
    "jingle": gen_jingle,
}


# ---------------------------------------------------------------- output

def finalize(x, fade_in=0.005, fade_out=0.025):
    n = len(x)
    mean = sum(x) / max(1, n)
    x = peak_norm([v - mean for v in x], PEAK)       # no DC on the speaker coil
    fi, fo = min(samples(fade_in), n), min(samples(fade_out), n)
    for i in range(fi):
        x[i] *= i / max(1, fi)
    for i in range(fo):
        x[n - 1 - i] *= i / max(1, fo)
    return x


def write_wav(path, x):
    frames = struct.pack("<%dh" % len(x), *(int(round(max(-1.0, min(1.0, v)) * 32767)) for v in x))
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(frames)


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    print("writing to", OUT_DIR)
    for name, generate in SOUNDS.items():
        rng.seed(name)
        x = finalize(generate())
        seconds = len(x) / RATE
        if seconds >= MAX_SECONDS:
            raise SystemExit("%s is %.2f s, must stay under %.1f s" % (name, seconds, MAX_SECONDS))
        path = os.path.join(OUT_DIR, name + ".wav")
        write_wav(path, x)
        print("  %-14s %5.2f s  %7d bytes" % (name, seconds, os.path.getsize(path)))
    print("done: %d files" % len(SOUNDS))


if __name__ == "__main__":
    main()
