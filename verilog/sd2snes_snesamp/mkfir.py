#!/usr/bin/env python3
"""Makes fir_coef.hex for resample.v: one half of a 64 tap lowpass, 128 points per
input sample, 18 bit two's complement. Entry i is h(i/128), 1.0 = 2^17."""
import math

TAPS, PHASES, BETA = 64, 128, 8.96  # Kaiser window, 90 dB; -6 dB at half the input rate


def bessel_i0(x):
    s = t = 1.0
    k = 1
    while t > s * 1e-17:
        t *= (x / 2 / k) ** 2
        s += t
        k += 1
    return s


def h(t):
    w = bessel_i0(BETA * math.sqrt(max(0.0, 1 - (t / (TAPS / 2)) ** 2))) / bessel_i0(BETA)
    return w * (1.0 if t == 0 else math.sin(math.pi * t) / (math.pi * t))


with open("fir_coef.hex", "w") as f:
    for i in range(TAPS // 2 * PHASES):
        f.write("%05x\n" % (min(131071, round(h(i / PHASES) * 131072)) & 0x3FFFF))
