#!/usr/bin/env python3
"""Make a folder of music for the player test: mkfiles.py folder
Needs lame. WAV names end in _rate; "mono" and "bad" have a meaning, too."""
import math, os, random, struct, subprocess, sys

out = sys.argv[1]
os.makedirs(out, exist_ok=True)
rnd = random.Random(1)

def samples(rate, seconds, channels):
    n = int(rate * seconds)
    f = rnd.uniform(80, 900)
    data = [int(9000 * math.sin(2 * math.pi * f * (1 + c * .5) * i / rate)
                + rnd.uniform(-6000, 6000))
            for i in range(n) for c in range(channels)]
    return struct.pack("<%dh" % len(data), *data)

def wav(name, rate, seconds, channels, extra=b"", ext=False, size=None, bits=16):
    data = samples(rate, seconds, channels)
    fmt = struct.pack("<HHIIHH", 0xfffe if ext else 1, channels, rate,
                      rate * channels * bits // 8, channels * bits // 8, bits)
    if ext:
        fmt += struct.pack("<HHIH", 22, bits, 3, 1) + bytes.fromhex("000000001000800000aa00389b71")
    chunks = b"fmt " + struct.pack("<I", len(fmt)) + fmt + extra
    chunks += b"data" + struct.pack("<I", len(data) if size is None else size) + data
    path = os.path.join(out, name)
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 4 + len(chunks)) + b"WAVE" + chunks)
    return path

tag = b"LIST" + struct.pack("<I", 7) + b"INFOabc\0"
wav("stereo_44100.wav", 44100, 3, 2)
wav("mono odd chunk_22050.wav", 22050, 4.01, 1, tag)
wav("extensible_48000.wav", 48000, 2.5, 2, ext=True)
wav("mono_8000.wav", 8000, 5, 1)
wav("no size_32000.wav", 32000, 2, 2, size=0xffffffff)
wav("short_44100.wav", 44100, 0.01, 2)
wav("empty bad_44100.wav", 44100, 0, 2)
wav("24 bit bad_44100.wav", 44100, 1, 2, bits=24)
wav("96 kHz bad_96000.wav", 96000, .5, 2)
open(os.path.join(out, "text bad.wav"), "w").write("not a wave file\n" * 40)
for name, loop in ("loop-1.pcm", 30000), ("no loop-2.pcm", 0), ("bad loop-3.pcm", 1 << 30):
    with open(os.path.join(out, name), "wb") as f:
        f.write(b"MSU1" + struct.pack("<I", loop) + samples(44100, 2, 2))
open(os.path.join(out, "bad-4.pcm"), "wb").write(b"NOPE" + bytes(4000))

tmp = wav("tmp_44100.wav", 44100, 4, 2)
for name, args in (("320", ["-b", "320"]), ("vbr", ["-V", "2"]), ("mono", ["-m", "m", "-b", "96"]),
                   ("48k", ["--resample", "48", "-b", "256"]), ("22k", ["--resample", "22.05", "-b", "64"]),
                   ("8k", ["--resample", "8", "-b", "16"])):
    subprocess.run(["lame", "--quiet", *args, tmp, os.path.join(out, name + ".mp3")], check=True)
os.remove(tmp)
d = bytearray(open(os.path.join(out, "320.mp3"), "rb").read())
size = 300000
open(os.path.join(out, "cover.mp3"), "wb").write(
    b"ID3\x03\0\0" + bytes([size >> 21, size >> 14 & 127, size >> 7 & 127, size & 127])
    + bytes(rnd.randrange(256) for i in range(size)) + d + b"TAG" + bytes(125))
for i in range(60):
    d[rnd.randrange(len(d))] = rnd.randrange(256)
open(os.path.join(out, "damaged.mp3"), "wb").write(d)
open(os.path.join(out, "cut.mp3"), "wb").write(d[:len(d) // 2 + 77])

# long ones to seek in: tones that never repeat, with noise in the middle, so
# that the bit rate changes
long = []
for i in range(30 * 32000):
    t = i / 32000
    long.append(int(rnd.uniform(-9000, 9000) if 10 < t < 15 else 3000 * math.sin(2 * math.pi * (200 + 7 * t) * t)))
raw = os.path.join(out, "tmp.raw")
open(raw, "wb").write(struct.pack("<%dh" % len(long), *long))
for name, args in (("seek vbr", ["-V", "2"]), ("seek vbr no header", ["-V", "2", "-t"]), ("seek abr", ["--abr", "100"]),
                   ("seek cbr no header", ["-b", "96", "-t"]), ("seek 16k", ["-V", "5", "--resample", "16"])):
    subprocess.run(["lame", "--quiet", "-r", "-s", "32", "-m", "m", *args, raw, os.path.join(out, name + ".mp3")],
                   check=True, stderr=subprocess.DEVNULL)
os.remove(raw)
open(os.path.join(out, "noise.mp3"), "wb").write(bytes(rnd.randrange(255) for i in range(50000)))
open(os.path.join(out, "empty.mp3"), "wb")
open(os.path.join(out, "readme.txt"), "w").write("no music\n")
os.makedirs(os.path.join(out, "folder.mp3"), exist_ok=True)
