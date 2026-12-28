#!/usr/bin/env python3
"""Test of the list that snesamp.c makes of a folder: order, titles, lengths,
first track, more than 99 files. Needs ./player and lame."""
import os, random, shutil, struct, subprocess, tempfile

here = os.path.dirname(os.path.abspath(__file__))
tmp = tempfile.mkdtemp()

def run(folder, start=None):
    out = subprocess.run([here + "/player", "-l", folder] + ([start] if start else []),
                         capture_output=True, check=True).stdout.decode("latin-1").splitlines()
    none = [l[8:] for l in out if l.startswith("none in ")]
    if none:
        return none[0], None, None, None, []
    i = [n for n, l in enumerate(out) if l.startswith("tracks ")][0]
    f = out[i].split()
    ms = [int(l.split()[1]) for l in out if l.startswith("time ")][0]
    rows = [l.split("\t") for l in out[i + 1:]]
    assert len(rows) == int(f[1])
    return None, int(f[3]), int(f[5]), ms, [(int(a), b) for a, b in rows]

def folder(name, files=()):
    path = os.path.join(tmp, name)
    os.makedirs(path)
    for f, data in files:
        with open(os.path.join(path.encode(), f.encode("latin-1") if isinstance(f, str) else f), "wb") as h:
            h.write(data)
    return path

def check(what, got, want):
    if got != want:
        print("FAIL", what, "\n got ", got, "\n want", want)
        raise SystemExit(1)
    print("ok  ", what)

def wav(seconds, rate=8000):
    n = int(seconds * rate) * 2
    return (b"RIFF" + struct.pack("<I", 36 + n) + b"WAVEfmt " +
            struct.pack("<IHHIIHH", 16, 1, 1, rate, 2 * rate, 2, 16) + b"data" + struct.pack("<I", n) + bytes(n))

def lame(seconds, *args):
    p = os.path.join(tmp, "in.raw")
    rnd = random.Random(2)
    # quiet, then noise: the bit rate varies
    n = int(44100 * seconds)
    open(p, "wb").write(bytes(2 * n * 2 // 3) + bytes(rnd.randrange(256) for i in range(2 * (n - n * 2 // 3))))
    # (into a pipe it can't fill in the header)
    subprocess.run(["lame", "--quiet", "-r", "-s", "44.1", "-m", "m", *args, p, p + ".mp3"], check=True)
    return open(p + ".mp3", "rb").read()

def sync7(n):
    return bytes([n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n & 127])

def tag(version, frames, pad=0, ext=b"", flags=0):
    body = ext
    for name, data in frames:
        size = {2: lambda n: n.to_bytes(3, "big"), 3: lambda n: n.to_bytes(4, "big"), 4: sync7}[version](len(data))
        body += name.encode() + size + (b"" if version == 2 else b"\0\0") + data
    body += bytes(pad)
    return b"ID3" + bytes([version, 0, flags]) + sync7(len(body)) + body

try:
    # order
    names = ["10 dez", "2 dois", "1 um", "Faixa 2", "faixa 10", "faixa 1", "faixa 002b", "a", "B", "c",
             "x 1-10", "x 1-9", "x 12345678901234567890", "x 9"]
    order = ["1 um", "2 dois", "10 dez", "a", "B", "c", "faixa 1", "Faixa 2", "faixa 002b", "faixa 10",
             "x 1-9", "x 1-10", "x 9", "x 12345678901234567890"]
    d = folder("order", [(n + ".wav", wav(1)) for n in names] + [("cover.jpg", b"x"), (".hidden.mp3", b"x")])
    os.mkdir(d + "/3 folder.mp3")
    check("natural order", [t for _, t in run(d)[4]], order)
    check("first track", run(d, "faixa 002b.wav")[1], order.index("faixa 002b"))
    check("no first track", run(d)[1:3], (0, 0))
    check("lost first track", run(d, "gone.wav")[1], 0)

    # names that FatFs has no long form for; the browser shows the short one
    d = folder("wide", [(n.encode(), wav(1)) for n in (
        "02 - Charlie Brown Jr. - O Que É Da Casa, É Da Casa ⧸ Papo Reto (Ao Vivo).wav", "10 - Fim：？ ＂x＂ ｜.wav",
        "1 - 日本.wav", "11 a 😀️ b…wav", "3 - Ação.wav", "4 - Ac\u0327a\u0303o ⧹.wav", "5 - ⧸" + "é" * 120 + ".wav",
        "6⧸.mp3x", "11 a 😀️ b….wav")])
    check("wide names", [t for _, t in run(d)[4]],
          ["1 - ??", "02 - Charlie Brown Jr. - O Que É Da Casa, É Da Casa / Papo Reto", "3 - Ação", "4 - Acao \\",
           ("5 - /" + "é" * 120)[:63], '10 - Fim:? "x" |', "11 a ? b."])
    check("first by short name", run(d, "02-Cha~1.wav".upper().replace(".WAV", ".wav"))[1], 1)
    check("first by long name", run(d, "3 - Ação.wav".encode("latin-1"))[1], 2)

    # lengths
    cbr = lame(20, "-b", "64", "-t")
    vbr = lame(20, "-V", "4")
    vbr_plain = lame(20, "-V", "4", "-t")
    f = [("1.wav", wav(7.5)), ("2.pcm", b"MSU1" + bytes(4 + 44100 * 4 * 3)), ("3.mp3", cbr), ("4.mp3", vbr),
         ("5.mp3", tag(3, [("APIC", bytes(300000))]) + vbr), ("6.mp3", b""), ("7.mp3", b"\x55" * 5000),
         ("8.wav", b"no"), ("9.mp3", lame(20, "--resample", "22.05", "-V", "5"))]
    got = [s for s, _ in run(folder("length", f))[4]]
    for i, want in enumerate([7, 3, 20, 20, 20, 0, 0, 0, 20]):
        assert abs(got[i] - want) <= (want > 7), (f[i][0], got[i], want)
    print("ok   lengths", got)
    s = run(folder("plain", [("1.mp3", vbr_plain)]))[4][0][0]
    print("ok   variable bit rate without header: %d s for 20 s (an estimate)" % s)

    # titles
    U = lambda s: b"\1" + s.encode("utf-16")
    B = lambda s: b"\2" + s.encode("utf-16-be")
    L = lambda s: b"\0" + s.encode("latin-1")
    T = lambda s: b"\3" + s.encode()
    cases = [
        (tag(3, [("TIT2", L("Canção")), ("TPE1", L("João"))]), "Canção - João"),
        (tag(3, [("TPE1", U("João")), ("APIC", bytes(200000)), ("TIT2", U("Coração\0"))]), "Coração - João"),
        (tag(4, [("TIT2", T("Ação “x” – y")), ("TPE1", T("Zé\0Outro"))], pad=100), 'Ação "x" - y - Zé'),
        (tag(2, [("TT2", L("Old")), ("TP1", L("Two"))]), "Old - Two"),
        (tag(4, [("TIT2", B("Big"))]), "Big"),
        (tag(3, [("TPE1", L("Only artist"))]), None),
        (tag(3, [("TIT2", L("T" * 80)), ("TPE1", L("A"))]), "T" * 63),
        (tag(3, [("TIT2", L("T" * 50)), ("TPE1", L("A" * 80))]), "T" * 50 + " - " + "A" * 10),
        (tag(4, [("TIT2", T("日本 a\u0301"))]), "?? a"),
        (tag(3, [("TIT2", L("E"))], ext=struct.pack(">IHI", 6, 0, 0), flags=0x40), "E"),
        (tag(4, [("TIT2", T("F"))], ext=sync7(6) + b"\1\0", flags=0x40), "F"),
        (tag(3, [("TIT2", b"")]), None),
        (tag(3, [("TIT2", L("   "))]), None),
        (tag(3, [("TIT2", b"\1")]), None),
        (b"ID3\x03\0\0\x7f\x7f\x7f\x7fTIT2\xff\xff\xff\xff\0\0\0x", None),
        (b"ID3\x03\0", None),
        (b"", None),
    ]
    d = folder("titles", [("%02d név ç.mp3" % i, t + cbr[:20000]) for i, (t, _) in enumerate(cases)])
    got = [t for _, t in run(d)[4]]
    for i, (_, want) in enumerate(cases):
        check("title %d" % i, got[i], want or "%02d név ç" % i)

    # damaged tags must not crash (the player is built with memory checks)
    rnd = random.Random(3)
    files = []
    for i in range(90):
        t = bytearray(cases[i % 5][0][:400] + cbr[:3000])
        for k in range(6):
            t[rnd.randrange(3, min(60, len(t)))] = rnd.randrange(256)
        files.append(("%d.mp3" % i, bytes(t)))
    check("damaged tags", len(run(folder("damaged", files))[4]), 90)

    # long lists
    d = folder("many", [("t%d.wav" % i, wav(.01)) for i in range(1, 251)])
    r = run(d)
    check("250 files", (r[1:3], r[4][0][1], r[4][98][1]), ((0, 151), "t1", "t99"))
    r = run(d, "t99.wav")
    check("start at 99", (r[1:3], r[4][0][1]), ((98, 151), "t1"))
    r = run(d, "t150.wav")
    check("start at 150", (r[1:3], r[4][0][1], len(r[4])), ((0, 151), "t150", 99))
    r = run(d, "t250.wav")
    check("start at the last", (r[1:3], r[4][0][1], r[4][98][1]), ((98, 151), "t152", "t250"))
    r = run(folder("huge", [("t%d.wav" % i, b"") for i in range(1, 2301)]))
    check("2300 files", (r[2], len(r[4])), (2201, 99))
    d = folder("99", [("t%d.mp3" % i, cases[1][0] + vbr) for i in range(99)])
    r = run(d)
    check("99 files", (r[1:3], len(r[4])), ((0, 0), 99))
    print("     99 files with covers take %d ms in the model" % r[3])

    # nothing to play
    check("no music", run(folder("none", [("a.txt", b"x"), ("b.sfc", b"x")]))[0], "none")
    check("no folder", run(tmp + "/gone")[0], "gone")
finally:
    shutil.rmtree(tmp)
