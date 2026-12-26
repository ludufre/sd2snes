"""Level and worst spur of single tones through the whole DAC, from the I2S pins."""
import subprocess, sys
from concurrent.futures import ThreadPoolExecutor
import numpy as np

CASES = [(44100, f) for f in (100, 1000, 5000, 10000, 15000, 18000, 20000)] + \
        [(48000, 1000), (48000, 20000), (32000, 14000), (22050, 1000), (22050, 9500), (16000, 7000), (8000, 3500)]


def run(case):
    rate, f = case
    out = subprocess.run(["./obj_dac/Vdac", "sine", str(rate), str(f), "44000"], capture_output=True, text=True)
    assert out.returncode == 0, out.stdout[-300:]
    y = np.array(out.stdout.split(), float)[4000:]
    n = len(y)
    w = np.kaiser(n, 16)
    spec = np.abs(np.fft.rfft(y * w))
    freq = np.arange(len(spec)) * 187500 / n
    near = abs(freq - f) < 60
    level = np.sqrt((spec[near] ** 2).sum() / (w ** 2).sum() * 2 / n) * np.sqrt(2) # peak of the tone
    peak = spec[near].max()
    aud = (freq > 20) & (freq < 20000) & (abs(freq - f) > 90)
    out_ = (freq >= 20000) & (abs(freq - f) > 90)
    noise = np.sqrt((spec[aud] ** 2).sum() / (spec[near] ** 2).sum())
    db = lambda v: 20 * np.log10(v)
    return "%6d Hz file, %6d Hz tone: %6.2f dB, spur below 20 kHz %6.1f dBc, above %6.1f dBc, noise below 20 kHz %6.1f dBc" % (
        rate, f, db(level / 16000), db(spec[aud].max() / peak), db(spec[out_].max() / peak), db(noise))


with ThreadPoolExecutor(3) as pool:
    for line in pool.map(run, CASES):
        print(line)
