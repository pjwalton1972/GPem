# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Turns a General MIDI SoundFont (.sf2) into the patches and timidity.cfg that GP2X programs play
# MIDI music with. The names are the ones Gravis gave them, as programs' own lists use those.
# usage: instruments.py <font.sf2> <output folder>      needs numpy
import os, struct, sys
import numpy as np

NAMES = '''acpiano britepno synpiano honky epiano1 epiano2 hrpschrd clavinet celeste glocken musicbox vibes marimba xylophon tubebell santur
hammond percorg rockorg church reedorg accordn harmonca concrtna nyguitar acguitar jazzgtr cleangtr mutegtr odguitar distgtr gtrharm
acbass fngrbass pickbass fretless slapbas1 slapbas2 synbass1 synbass2 violin viola cello contraba tremstr pizzcato harp timpani
marcato slowstr synstr1 synstr2 choir doo voices orchhit trumpet trombone tuba mutetrum frenchrn hitbrass synbras1 synbras2
sprnosax altosax tenorsax barisax oboe englhorn bassoon clarinet piccolo flute recorder woodflut bottle shakazul whistle ocarina
sqrwave sawwave calliope chiflead charang voxlead lead5th basslead newage warmpad polysyn ghostie bowglass metalpad halopad sweeper
aurora soundtrk crystal atmosphr freshair unicorn echovox startrak sitar banjo shamisen koto kalimba bagpipes fiddle shannai
carillon agogo steeldrm woodblk taiko toms syntom revcym fx-fret fx-blow seashore jungle telephon helicptr applause pistol'''.split()
# Drums: key, name, and the note their usual list plays them at
DRUMS = '''27 highq 65, 28 slap, 29 scratch1, 30 scratch2, 31 sticks 60, 32 sqrclick 60, 33 metclick 60, 34 metbell 60, 35 kick1, 36 kick2,
37 stickrim, 38 snare1, 39 claps, 40 snare2, 41 tomlo2, 42 hihatcl, 43 tomlo1, 44 hihatpd, 45 tommid2, 46 hihatop, 47 tommid1, 48 tomhi2,
49 cymcrsh1, 50 tomhi1, 51 cymride1 60, 52 cymchina, 53 cymbell, 54 tamborin 60, 55 cymsplsh, 56 cowbell, 57 cymcrsh2, 58 vibslap,
59 cymride2 60, 60 bongohi, 61 bongolo, 62 congahi1, 63 congahi2 62, 64 congalo 62, 65 timbaleh 60, 66 timbalel 60, 67 agogohi 60,
68 agogolo 60, 69 cabasa, 70 maracas 60, 71 whistle1 60, 72 whistle2 60, 73 guiro1, 74 guiro2 60, 75 clave, 76 woodblk1 60,
77 woodblk2 60, 78 cuica1, 79 cuica2, 80 triangl1 60, 81 triangl2 60, 82 shaker, 83 jingles 92, 84 belltree, 85 castinet, 86 surdo1, 87 surdo2'''

d = open(sys.argv[1], 'rb').read()
out = sys.argv[2]
os.makedirs(out + '/instruments', exist_ok=True)

def chunks(at, end):
    while at + 8 <= end:
        size = struct.unpack_from('<I', d, at + 4)[0]
        yield d[at:at + 4], at + 8, size
        at += 8 + size + (size & 1)
c = {}
for name, at, size in chunks(12, len(d)):
    if name == b'LIST':
        for n, a, s in chunks(at + 4, at + size): c[n] = (a, s)
def records(name, fmt):
    a, s = c[name]; k = struct.calcsize(fmt)
    return [struct.unpack_from(fmt, d, a + i) for i in range(0, s - k + 1, k)]
sound = np.frombuffer(d, '<i2', c[b'smpl'][1] // 2, c[b'smpl'][0])
phdr, pbag, pgen = records(b'phdr', '<20sHHHIII'), records(b'pbag', '<HH'), records(b'pgen', '<Hh')
inst, ibag, igen = records(b'inst', '<20sH'), records(b'ibag', '<HH'), records(b'igen', '<Hh')
shdr = records(b'shdr', '<20sIIIIIBbHH')

START, END, LSTART, LEND, FC, Q, MODFC, PAN = 0, 1, 2, 3, 8, 9, 11, 17
ATTACK, HOLD, DECAY, SUSTAIN, RELEASE, INST, KEYS, VELS, ATT, COARSE, FINE, SAMPLE, MODES, SCALE, ROOT = 34, 35, 36, 37, 38, 41, 43, 44, 48, 51, 52, 53, 54, 56, 58
DEFAULT = {FC: 13500, ATTACK: -12000, HOLD: -12000, DECAY: -12000, RELEASE: -12000, SCALE: 100, ROOT: -1}

def zones(first, last, bags, gens, final):
    every = {}
    for b in range(first, last):
        g = dict(gens[bags[b][0]:bags[b + 1][0]])
        if final in g: yield {**every, **g}
        elif b == first: every = g
def span(g, k): v = g.get(k, 0x7F00) & 0xFFFF; return v & 255, v >> 8

def regions(bank, program, velocity=95):
    found = []
    for i, p in enumerate(phdr[:-1]):
        if (p[2], p[1]) != (bank, program): continue
        for pz in zones(p[3], phdr[i + 1][3], pbag, pgen, INST):
            pk, pv = span(pz, KEYS), span(pz, VELS)
            n = pz[INST]
            for iz in zones(inst[n][1], inst[n + 1][1], ibag, igen, SAMPLE):
                ik, iv = span(iz, KEYS), span(iz, VELS)
                if not (max(pv[0], iv[0]) <= velocity <= min(pv[1], iv[1])): continue
                lo, hi = max(pk[0], ik[0]), min(pk[1], ik[1])
                if lo > hi: continue
                g = {**DEFAULT, **iz}
                for k, v in pz.items():
                    if k not in (INST, KEYS, VELS): g[k] = g.get(k, 0) + v
                found.append((lo, hi, g))
    return found

def freq(key): return 440.0 * 2 ** ((key - 69) / 12)
def seconds(t): return 2 ** (max(min(t, 8000), -12000) / 1200)
def gain(g): return g.get('boost', 1) * 10 ** (-max(g.get(ATT, 0), 0) * 0.4 / 200) # as synths made for these fonts take it

def lowpass(x, cutoff, rate):
    """cutoff: in Hz, one for each 32 samples"""
    y = np.empty(len(x)); x1 = x2 = y1 = y2 = 0.0
    for at in range(0, len(x), 32):
        w = 2 * np.pi * min(cutoff[min(at // 32, len(cutoff) - 1)], rate * 0.45) / rate; a = np.sin(w) / (2 * 0.7071); cs = np.cos(w)
        b0 = (1 - cs) / 2 / (1 + a); b1 = 2 * b0; a1 = -2 * cs / (1 + a); a2 = (1 - a) / (1 + a)
        for i in range(at, min(at + 32, len(x))):
            v = x[i]
            o = b0 * v + b1 * x1 + b0 * x2 - a1 * y1 - a2 * y2
            x2, x1, y2, y1 = x1, v, y1, o; y[i] = o
    return y

def cutoffs(g, n, rate, pitch):
    """The filter over n samples, with its envelope, for a sound that will be played `pitch` times as fast."""
    t = np.arange(0, n + 32, 32) / rate / pitch
    a, h, dc = (seconds(g.get(k, -12000)) for k in (26, 27, 28)); level = 1 - min(max(g.get(29, 0), 0), 1000) / 1000
    e = np.where(t < a, t / a, np.where(t < a + h, 1, np.maximum(1 - (t - a - h) / dc, level)))
    return 8.176 * 2 ** (np.minimum(g[FC] + g.get(MODFC, 0) * e, 13500) / 1200) / pitch

def take(g, key):
    """A region's sound: samples, loop or None, their rate, and the cents it's off when key is played."""
    s = shdr[g[SAMPLE]]
    a, b = s[1] + g.get(START, 0) + 32768 * g.get(4, 0), s[2] + g.get(END, 0) + 32768 * g.get(12, 0)
    ls, le = s[3] + g.get(LSTART, 0) + 32768 * g.get(45, 0) - a, s[4] + g.get(LEND, 0) + 32768 * g.get(50, 0) - a
    x = sound[a:b].astype(float)
    loop = (ls, le) if g.get(MODES, 0) & 1 and 0 <= ls < le <= len(x) and le - ls > 4 else None
    rate = s[5]
    root = g[ROOT] if g[ROOT] >= 0 else s[6]
    cents = (key - root) * g[SCALE] + g.get(COARSE, 0) * 100 + g.get(FINE, 0) + s[7]
    fc = cutoffs(g, len(x), rate, 2 ** (cents / 1200))
    if fc.min() < min(rate * 0.4, 12000 / 2 ** (cents / 1200)):
        if loop: # go round until the filter has settled, and keep a later turn
            n = le - ls; turns = max(2, int(np.ceil(2000 / n)) + 1)
            y = np.concatenate([x[:le]] + [x[ls:le]] * (turns - 1))
            f = cutoffs(g, len(y), rate, 2 ** (cents / 1200)); f[le // 32 + 1:] = f[le // 32] # as it is where the loop ends
            y = lowpass(y, f, rate)
            x = np.concatenate([y[:le], y[-n:]]); loop = (le, le + n)
        else: x = lowpass(x, fc, rate)
    elif loop: x = x[:le + 1] if le < len(x) else x
    return x, loop, rate, cents

def halve(x, loop): # to half the rate
    if loop and (loop[1] - loop[0]) & 1: # a loop of an odd length: go round twice
        x = np.concatenate([x[:loop[1]], x[loop[0]:loop[1]], x[loop[1]:]]); loop = (loop[0], loop[1] * 2 - loop[0])
    k = np.array([-1, 0, 9, 16, 9, 0, -1]) / 32
    y = np.convolve(np.pad(x, 3, 'edge'), k, 'valid')
    o = loop[0] & 1 if loop else 0
    return y[o::2], ((loop[0] - o) // 2, (loop[1] - o) // 2) if loop else None

def rate_byte(v): # 6 bits, and how far to shift them
    v = max(1, min(int(round(v)), 63 << 9))
    for s in range(4):
        if v >> (3 * s) <= 63: return (3 - s) << 6 | max(v >> (3 * s), 1)
def envelope(g):
    level = min(max(g.get(SUSTAIN, 0), 0) / 10, 36.0)
    top, hold = 254, seconds(g[HOLD])
    after = 252 if hold > 0.01 else top
    sustain = min(int(254 * (1 - level / 36.12)), after)
    rise = seconds(g[ATTACK])
    rates = [rate_byte(23.6 / max(rise, 0.0005)), rate_byte(0.186 / hold), rate_byte(65.3 / seconds(g[DECAY])), rate_byte(130.6 / max(seconds(g[RELEASE]), 0.05)), 0x3F, 0x3F]
    first = top
    if rise > 0.03: # it should rise evenly, but Timidity's steps are in decibels: do it in two
        first, after, sustain = 170, top, min(int(254 * (1 - level / 36.12)), top)
        rates[0], rates[1] = rate_byte(23.6 / rise * 170 / 254 / .25), rate_byte(23.6 / rise * 84 / 254 / .75)
    return bytes(rates + [first, after, sustain, 0, 0, 0])

def patch(name, found, drum=None):
    """found: regions that don't overlap. drum: (its key, the note it's played at)"""
    found = sorted(found, key=lambda r: r[0])
    # Timidity takes the sample whose root is nearest the note, so roots go where the boundaries come out right.
    edge = [freq(found[0][0] - .5)] + [(freq(a[1]) * freq(b[0])) ** .5 for a, b in zip(found, found[1:])] + [freq(found[-1][1] + .5)]
    best = None
    for t in np.linspace(0.02, 0.98, 97):
        r = [edge[0] + (edge[1] - edge[0]) * t]
        for e in edge[1:-1]: r.append(2 * e - r[-1])
        miss = sum(max(a - x, x - b, 0) / x if x > 0 else 9 for x, a, b in zip(r, edge, edge[1:]))
        if best is None or miss < best[0]: best = (miss, r)
    roots = best[1] if best[0] == 0 else [(a + b) / 2 for a, b in zip(edge, edge[1:])]
    most = max(gain(g) for _, _, g in found)
    body = b''; peak = 0
    for (lo, hi, g), want in zip(found, roots):
        if drum: key, want = drum[0], freq(drum[1])
        else: key = (lo + hi) // 2
        x, loop, rate, cents = take(g, key)
        # The rate that plays it in tune at `want`: Timidity plays at rate * note / root.
        true = rate * 2 ** (cents / 1200) * (1 if drum else want / freq(key))
        if not drum and rate * 2 ** (cents / 1200) > 30000: x, loop = halve(x, loop); true /= 2 # few played above 22 kHz
        while true > 65000 or (true > 48000 and drum): x, loop = halve(x, loop); true /= 2
        r = max(int(round(true)), 1000)
        root = want * r / true
        x = x * (gain(g) / most); peak = max(peak, np.abs(x).max() if len(x) else 0)
        data = np.clip(np.round(x), -32768, 32767).astype('<i2').tobytes()
        ls, le = loop if loop else (0, len(x) - 1)
        modes = 1 | (4 | 32 if loop else 0) | 64
        pan = max(0, min(15, int(round((g.get(PAN, 0) / 1000 + .5) * 15 + .01))))
        body += struct.pack('<7sBIIIHIIIhB', name[:7].encode(), 0, len(data), ls * 2, le * 2, r, int(freq(lo) * 1000), int(freq(hi) * 1000), int(root * 1000), 0, pan)
        body += envelope(g) + bytes(6) + struct.pack('<BHH', modes, 60, 1024) + bytes(36) + data
    head = b'GF1PATCH110\0ID#000002\0' [:22] + b'Made by GPem from TimGM6mb. GPL 2'.ljust(60, b'\0')
    head += struct.pack('<BBBHHI', 1, 14, 0, len(found), 127, len(body)) + bytes(36)
    head += struct.pack('<H16sIB', 0, name[:16].encode(), len(body), 1) + bytes(40) + struct.pack('<BBIB', 0, 0, len(body), len(found)) + bytes(40)
    assert len(head) == 239
    open('%s/instruments/%s.pat' % (out, name), 'wb').write(head + body)
    return most

def power(g):
    s = shdr[g[SAMPLE]]; x = sound[s[1]:s[2]].astype(float)
    return gain(g) * np.sqrt((x ** 2).mean())

def one_each(found):
    """One region for each key: of any that overlap, the loudest and widest first, made as loud as them all."""
    kept = []
    loud = {id(g): power(g) for _, _, g in found}
    for lo, hi, g in sorted(found, key=lambda r: (-round(gain(r[2]) * np.abs(sound[shdr[r[2][SAMPLE]][1]:shdr[r[2][SAMPLE]][2]]).max() / 3000), -(r[1] - r[0]), abs(r[2].get(PAN, 0)))):
        free = [k for k in range(lo, hi + 1) if not any(a <= k <= b for a, b, _ in kept)]
        while free:
            n = 1
            while n < len(free) and free[n] == free[0] + n: n += 1

            mid = (free[0] + free[n - 1]) // 2
            both = np.sqrt(sum(loud[id(o)] ** 2 for a, b, o in found if a <= mid <= b)) / max(loud[id(g)], 1e-9)
            kept.append((free[0], free[n - 1], {**g, 'boost': min(both, 2)})); free = free[n:]
    # Some hardly change with the key, which Timidity can't do: give those a copy for every few keys.
    split = []
    for lo, hi, g in kept:
        s = shdr[g[SAMPLE]]
        if g[SCALE] > 80 or lo == hi or s[2] - s[1] > 40000: split.append((lo, hi, g)); continue
        size = 4 if s[2] - s[1] < 8000 else 8
        cuts = [lo] + [k for k in range(36, 89, size) if lo < k <= hi]
        split += [(a, b - 1, g) for a, b in zip(cuts, cuts[1:] + [hi + 1])]
    return split

lists = ['# General MIDI instruments for GPem, made from TimGM6mb by Tim Brechbill: see gp2x/README.md', 'dir /usr/local/lib/timidity', '', 'bank 0']
for i, name in enumerate(NAMES):
    found = one_each(regions(0, i))
    lists.append('%d instruments/%s amp=%d keep=env' % (i, name, round(100 * patch(name, found))))
lists += ['', 'drumset 0']
kit = regions(128, 0)
for item in DRUMS.replace('\n', ' ').split(','):
    f = item.split(); key = int(f[0]); note = int(f[2]) if len(f) > 2 else key
    found = one_each([(key, key, g) for lo, hi, g in kit if lo <= key <= hi])[:1]
    if not found: continue
    loops = bool(found[0][2].get(MODES, 0) & 1)
    lists.append('%d instruments/%s amp=%d%s%s' % (key, f[1], round(100 * patch(f[1], found, (key, note))), ' note=%d' % note if note != key else '', ' keep=loop keep=env' if loops else ''))
open(out + '/timidity.cfg', 'w').write('\n'.join(lists) + '\n')
