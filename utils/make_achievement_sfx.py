#!/usr/bin/env python3
"""make_achievement_sfx.py -- generate misc/sfx_achievement.pcm, the sound the cartridge plays
through the MSU-1 DAC when the sd2snes+ Link sees a RetroAchievements unlock (src/netblk.h,
RA_SFX).  The firmware reads it from /sd2snes/sfx_achievement.pcm; a missing file is silent.

Everything is synthesized here, nothing sampled.  The file is a plain MSU-1 PCM ("MSU1", the
u32 loop point, 44.1 kHz 16-bit stereo) with L == R, so the base core, which plays mono bodies,
keeps only half of it in PSRAM (msu1.c menusfx_stream_mono).  The in-game sound is the only
effect in the menu's 256 KB effect window (game_sfx_play drops the menu's cache first): a mono
body fits up to about 2.97 s, but the Mk.II's fpga_basex (Sufami Turbo, BS-LoROM, Gamars, a
cart with a .mpk) plays stereo bodies only, and there the body has to fit the window whole,
1.486 s.  A body that does not fit is silent, not cut, so every variant stays at 1.4 s or less.

Variants (--variant):
  classic  the first one: a quick rising C major arpeggio (C6 E6 G6) landing on C7, small bells
           (fundamental, octave, twelfth), about 0.45 s, peak about -6 dBFS.
  a        fanfare: a brass pickup on the dominant (G5 B5 D6) resolving into a held C major
           chord (C5 C6 E6 G6) with a bell sparkle on top and a short room, about 1.3 s.
  b        chime: a fast cascade of glassy FM bells up an A major chord (E6 .. A7) over a
           ringing A major bell chord with a long tail, about 1.4 s.
  c        triumphal: a low brass rising fourth (G4, C5) into a swelling C power chord (fifth
           and octave, C4 C5 G5 C6) with a soft drum hit under it, about 1.35 s.
The new variants peak at -3 dBFS and keep most of their energy between 500 Hz and 4 kHz, so
they cut through a game's music.

    python3 utils/make_achievement_sfx.py                  # b, the shipped one -> misc/sfx_achievement.pcm
    python3 utils/make_achievement_sfx.py --variant b -o x.pcm --wav x.wav
"""
import argparse
import math
import os
import struct
import wave

SR = 44100
TWO_PI = 2 * math.pi

# ---- classic (unchanged: the first shipped sample, byte for byte) ----

PEAK = 0.5                                   # about -6 dBFS, like misc/sfx_confirm.pcm
NOTES = [                                    # (start s, frequency Hz, decay s, level)
    (0.000, 1046.50, 0.09, 0.70),            # C6
    (0.055, 1318.51, 0.09, 0.70),            # E6
    (0.110, 1567.98, 0.10, 0.75),            # G6
    (0.165, 2093.00, 0.16, 1.00),            # C7, the one that rings
]
PARTIALS = [(1.0, 1.00, 1.0), (2.0, 0.30, 0.6), (3.0, 0.12, 0.4)]   # (ratio, level, decay factor)
ATTACK = 0.003
LENGTH = 0.45
FADE = 0.03                                  # the last 30 ms go to zero, whatever is left


def render_classic():
    n = int(round(LENGTH * SR))
    out = [0.0] * n
    for start, f, decay, level in NOTES:
        i0 = int(round(start * SR))
        for ratio, plevel, dfac in PARTIALS:
            w = 2 * math.pi * f * ratio / SR
            d = decay * dfac
            for i in range(i0, n):
                t = (i - i0) / SR
                env = min(1.0, t / ATTACK) * math.exp(-t / d)
                if env < 1e-4 and t > ATTACK:
                    break
                out[i] += level * plevel * env * math.sin(w * (i - i0))
    fade0 = n - int(round(FADE * SR))
    for i in range(fade0, n):
        out[i] *= (n - i) / (n - fade0)
    peak = max(abs(x) for x in out)
    return [x * PEAK / peak for x in out]


# ---- building blocks of the newer variants ----

def note(name):
    """'C6', 'F#5', 'Bb4' -> Hz (A4 = 440)."""
    steps = {"C": -9, "D": -7, "E": -5, "F": -4, "G": -2, "A": 0, "B": 2}
    s = steps[name[0]]
    rest = name[1:]
    if rest[0] == "#":
        s, rest = s + 1, rest[1:]
    elif rest[0] == "b":
        s, rest = s - 1, rest[1:]
    return 440.0 * 2 ** ((s + 12 * (int(rest) - 4)) / 12)


def cents(c):
    return 2 ** (c / 1200)


def bell(buf, t0, f, level, decay, ratio, index, idecay, detune=0.0, attack=0.002):
    """FM bell: a carrier at f modulated at ratio * f, the index falling with idecay (the bright
    strike that mellows), amplitude falling with decay.  detune (cents) splits it in two voices
    a little apart, the slow beat of a real bell."""
    voices = [(f * cents(detune), 0.5), (f * cents(-detune), 0.5)] if detune else [(f, 1.0)]
    i0 = int(round(t0 * SR))
    n = len(buf)
    for fv, vl in voices:
        wc = TWO_PI * fv / SR
        wm = wc * ratio
        lv = level * vl
        for i in range(i0, n):
            k = i - i0
            t = k / SR
            env = min(1.0, t / attack) * math.exp(-t / decay)
            if env < 1e-5 and t > attack:
                break
            buf[i] += lv * env * math.sin(wc * k + index * math.exp(-t / idecay) * math.sin(wm * k))


def brass(buf, t0, dur, f, level, top=5000.0, bright=0.08, swell=0.0, vib=0.0,
          vib_rate=5.5, vib_delay=0.18, release=0.10, detune=0.0):
    """Brass-like additive voice: the harmonics of a sawtooth up to `top` Hz.  The upper ones
    come in a little later and fade back after the attack (time constant `bright`), the blat of
    a horn; `swell` makes the sustain grow by that fraction over the note; a delayed vibrato;
    a raised-cosine release after `dur`.  detune doubles it into a slow chorus."""
    voices = [(cents(detune), 0.5), (cents(-detune), 0.5)] if detune else [(1.0, 1.0)]
    nh = max(1, int(top // f))
    i0 = int(round(t0 * SR))
    nd = int(round(dur * SR))
    nr = int(round(release * SR))
    end = min(len(buf), i0 + nd + nr)
    for dv, vl in voices:
        fv = f * dv
        hs = [(h, 1.0 / h, 0.006 + 0.0015 * h) for h in range(1, nh + 1)]
        ph = 0.0
        for i in range(i0, end):
            k = i - i0
            t = k / SR
            vt = t - vib_delay
            vdep = vib * min(1.0, vt / 0.15) if vt > 0 else 0.0
            ph += TWO_PI * fv * (1.0 + vdep * math.sin(TWO_PI * vib_rate * t)) / SR
            g = level * vl * (1.0 + swell * min(1.0, t / max(dur, 1e-3)))
            if k >= nd:
                g *= 0.5 * (1.0 + math.cos(math.pi * (k - nd) / nr))
            br = 0.55 + 0.45 * math.exp(-t / bright)
            s = 0.0
            for h, a, att in hs:
                e = min(1.0, t / att)
                if h > 3:
                    e *= br
                s += a * e * math.sin(h * ph)
            buf[i] += g * s


def drum(buf, t0, f0, f1, level, decay):
    """A soft drum hit: a sine sweeping down from f0 to f1 under a fast decay."""
    i0 = int(round(t0 * SR))
    ph = 0.0
    for i in range(i0, len(buf)):
        t = (i - i0) / SR
        env = min(1.0, t / 0.002) * math.exp(-t / decay)
        if env < 1e-5 and t > 0.002:
            break
        ph += TWO_PI * (f1 + (f0 - f1) * math.exp(-t / 0.03)) / SR
        buf[i] += level * env * math.sin(ph)


def reverb(x, wet, size=1.0, damp=0.3):
    """Schroeder room: four damped combs in parallel, two allpasses in series.  size scales the
    comb feedback (the tail length).  Returns dry + wet."""
    combs = [(1116, 0.80), (1188, 0.79), (1277, 0.78), (1356, 0.77)]
    n = len(x)
    acc = [0.0] * n
    for d, g in combs:
        g = min(0.95, g * size)
        y = [0.0] * n
        lp = 0.0
        for i in range(n):
            fb = y[i - d] if i >= d else 0.0
            lp = fb * (1 - damp) + lp * damp
            y[i] = x[i] + g * lp
            acc[i] += y[i]
    for d, g in [(556, 0.5), (225, 0.5)]:
        y = [0.0] * n
        for i in range(n):
            xd = acc[i - d] if i >= d else 0.0
            yd = y[i - d] if i >= d else 0.0
            y[i] = -g * acc[i] + xd + g * yd
        acc = y
    return [x[i] + wet * 0.25 * acc[i] for i in range(n)]


def highpass(x, fc):
    """One-pole high-pass: no DC, no rumble under the band that matters."""
    a = 1.0 / (1.0 + TWO_PI * fc / SR)
    y = [0.0] * len(x)
    px = py = 0.0
    for i, v in enumerate(x):
        py = a * (py + v - px)
        px = v
        y[i] = py
    return y


def lowpass(x, fc):
    """One-pole low-pass: takes the edge off the FM sidebands far above the band."""
    a = math.exp(-TWO_PI * fc / SR)
    y = [0.0] * len(x)
    py = 0.0
    for i, v in enumerate(x):
        py = (1 - a) * v + a * py
        y[i] = py
    return y


def finish(x, fade, peak_db=-3.0):
    """Raised-cosine fade over the last `fade` s (the last sample is exactly 0), then the peak
    to peak_db."""
    n = len(x)
    nf = int(round(fade * SR))
    for k in range(nf):
        x[n - nf + k] *= 0.5 * (1.0 + math.cos(math.pi * k / (nf - 1)))
    p = max(abs(v) for v in x)
    g = 10 ** (peak_db / 20) / p
    return [v * g for v in x]


# ---- the variants ----

def render_a():
    """Fanfare: V (G5 B5 D6) -> I (C5 C6 E6 G6), brass, bell sparkle, short room."""
    n = int(round(1.30 * SR))
    b = [0.0] * n
    for t0, nm in [(0.000, "G5"), (0.075, "B5"), (0.150, "D6")]:
        brass(b, t0, 0.055, note(nm), 0.50, bright=0.03, release=0.035, detune=4)
    t1 = 0.235
    for nm, lv in [("C5", 0.30), ("C6", 0.45), ("E6", 0.36), ("G6", 0.36)]:
        brass(b, t1, 0.62, note(nm), lv, bright=0.10, swell=0.10, vib=0.004,
              release=0.16, detune=5)
    bell(b, t1, note("C7"), 0.30, 0.45, 2.0, 2.0, 0.08, detune=3)
    bell(b, t1 + 0.09, note("G7"), 0.14, 0.35, 2.0, 1.5, 0.06, detune=3)
    b = reverb(highpass(b, 200.0), wet=0.35, size=1.0)
    return finish(b, 0.20)


def render_b():
    """Chime: glassy FM bells up A major (E6 A6 C#7 E7 A7) over a ringing A major bell chord."""
    n = int(round(1.40 * SR))
    b = [0.0] * n
    for k, nm in enumerate(["E6", "A6", "C#7", "E7", "A7"]):
        bell(b, 0.045 * k, note(nm), 0.34 - 0.03 * k, 0.26, 3.0, 1.0 - 0.1 * k, 0.05, detune=5)
    t1 = 0.235
    for nm, lv in [("A5", 0.40), ("C#6", 0.32), ("E6", 0.32), ("A6", 0.28)]:
        # 2.4: inharmonic like a bell, and its lowest sideband (1.4 f) stays above the band's floor
        bell(b, t1, note(nm), lv, 0.48, 2.4, 2.0, 0.30, detune=3, attack=0.004)
    for t0, nm, lv in [(0.52, "E7", 0.12), (0.60, "A7", 0.09), (0.70, "C#7", 0.07)]:
        bell(b, t0, note(nm), lv, 0.22, 3.0, 1.0, 0.05, detune=6)
    b = reverb(lowpass(highpass(b, 250.0), 4500.0), wet=0.55, size=1.05, damp=0.35)
    return finish(b, 0.28)


def render_c():
    """Triumphal: low brass rising fourth (G4 C5) into a swelling C power chord (C4 C5 G5 C6)."""
    n = int(round(1.35 * SR))
    b = [0.0] * n
    for t0, nm in [(0.000, "G4"), (0.115, "C5")]:
        brass(b, t0, 0.085, note(nm), 0.55, top=4500, bright=0.04, release=0.04, detune=6)
        brass(b, t0, 0.085, 2 * note(nm), 0.22, top=4500, bright=0.04, release=0.04)
    t1 = 0.235
    for nm, lv in [("C4", 0.22), ("C5", 0.45), ("G5", 0.38), ("C6", 0.30)]:
        brass(b, t1, 0.78, note(nm), lv, top=4500, bright=0.12, swell=0.25, vib=0.005,
              vib_rate=5.0, vib_delay=0.30, release=0.16, detune=7)
    drum(b, t1, 180.0, 70.0, 0.55, 0.10)
    b = reverb(highpass(b, 90.0), wet=0.30, size=1.0)
    return finish(b, 0.16)


VARIANTS = {"classic": render_classic, "a": render_a, "b": render_b, "c": render_c}


def to_s16(mono):
    return [max(-32768, min(32767, int(round(s * 32767)))) for s in mono]


def encode(mono):
    body = bytearray()
    for v in to_s16(mono):
        body += struct.pack("<hh", v, v)
    return b"MSU1" + struct.pack("<I", len(mono)) + bytes(body)


def write_wav(path, mono):
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(struct.pack("<%dh" % len(mono), *to_s16(mono)))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("-o", "--out", default=os.path.join(here, "..", "misc", "sfx_achievement.pcm"))
    ap.add_argument("--variant", choices=sorted(VARIANTS), default="b")
    ap.add_argument("--wav", help="also write a 16-bit mono WAV, to listen to it")
    a = ap.parse_args()
    mono = VARIANTS[a.variant]()
    data = encode(mono)
    with open(a.out, "wb") as f:
        f.write(data)
    print(f"wrote {os.path.normpath(a.out)} ({len(data)} bytes, {len(mono) / SR:.3f} s)")
    if a.wav:
        write_wav(a.wav, mono)
        print(f"wrote {os.path.normpath(a.wav)}")


if __name__ == "__main__":
    main()
