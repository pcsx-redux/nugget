#!/usr/bin/env python3
# Generates demo-song.it, an original song written for this demo, samples included; it is under this
# repository's license. Convert it with PCSX-Redux's itconv to get the two files the demo embeds:
#
#   python3 make-demo-song.py demo-song.it
#   itconv demo-song.it -u -r hall -o song.psit -s song.smp
#
# It is there to show what the player does: chords on one channel with New Note Actions, volume, panning and
# pitch envelopes, a sustain loop left at the key off, and MIDI macros that drive the SPU itself: noise with a
# hardware ADSR for the hi-hats, reverb on three channels, pitch modulation for the bell.
import math
import random
import struct
import sys

RATE = 22050


def clip(v):
    return max(-32767, min(32767, int(round(v))))


def pluck(freq, seconds):
    # Karplus-Strong: a burst of noise in a delay line that loses its highs a little on each pass
    rnd = random.Random(7)
    n = int(RATE / freq)
    line = [rnd.uniform(-1, 1) for _ in range(n)]
    for _ in range(3):
        line = [(line[i] + line[i - 1]) / 2 for i in range(n)]
    out = []
    for i in range(int(RATE * seconds)):
        v = line[i % n]
        line[i % n] = 0.996 * (0.5 * v + 0.5 * line[(i + 1) % n])
        out.append(v)
    peak = max(abs(v) for v in out)
    fade = len(out) * 3 // 4
    return [clip(26000 * v / peak * min(1.0, (len(out) - i) / (len(out) - fade))) for i, v in enumerate(out)], n


def pad():
    # Three slightly detuned saws made of a few partials, over a length where all of them come back
    n, base = 8192, 97
    out = [0.0] * n
    for cycles, gain in ((base, 1.0), (base + 1, 0.7), (base - 1, 0.7)):
        for h in range(1, 9):
            for i in range(n):
                out[i] += gain / h**1.5 * math.sin(2 * math.pi * cycles * h * i / n + h * cycles)
    peak = max(abs(v) for v in out)
    return [clip(24000 * v / peak) for v in out], base * RATE / n


def bass():
    n = 256
    out = [math.sin(2 * math.pi * i / n) + 0.5 * math.sin(4 * math.pi * i / n) + 0.25 * math.sin(6 * math.pi * i / n) for i in range(n)]
    peak = max(abs(v) for v in out)
    return [clip(28000 * v / peak) for v in out], RATE / n


def lead():
    # An attack with a brighter tone, a sustain loop, and an ending that is only heard once the key is off
    n = 100
    out = []
    for i in range(n * 80):
        t = i / (n * 80)
        bright = 0.9 * math.exp(-10 * t) + 0.25
        v = math.sin(2 * math.pi * i / n) + bright * (math.sin(6 * math.pi * i / n) / 2 + math.sin(10 * math.pi * i / n) / 4)
        out.append(v * (1.0 if t < 0.5 else (1 - t) * 2))
    peak = max(abs(v) for v in out)
    return [clip(22000 * v / peak) for v in out], RATE / n, (n * 30, n * 32)


def bell():
    n = 64
    return [clip(26000 * math.sin(2 * math.pi * i / n)) for i in range(n)], RATE / n


def kick():
    out, phase = [], 0.0
    for i in range(5600):
        t = i / RATE
        phase += (48 + 180 * math.exp(-t * 38)) / RATE
        out.append(clip(31000 * math.sin(2 * math.pi * phase) * math.exp(-t * 14) * min(1.0, (5600 - i) / 400)))
    return out


def snare():
    rnd = random.Random(3)
    out, low = [], 0.0
    for i in range(4200):
        t = i / RATE
        low = 0.55 * low + 0.45 * rnd.uniform(-1, 1)
        tone = math.sin(2 * math.pi * 190 * t) * math.exp(-t * 32)
        out.append(clip(26000 * (0.9 * low * math.exp(-t * 20) + 0.6 * tone) * min(1.0, (4200 - i) / 300)))
    return out


def c5(freq):
    # the rate at which a sample whose own pitch is `freq` plays C-5, 523.25 Hz
    return int(round(RATE * 523.2511 / freq))


def sample(name, pcm, rate, volume=64, loop=None, sustain=None):
    return dict(name=name, pcm=pcm, rate=rate, volume=volume, loop=loop, sustain=sustain)


def env(nodes, loop=None, sustain=None):
    return dict(nodes=nodes, loop=loop, sustain=sustain)


def instrument(name, smp, nna=0, dct=0, dca=0, fade=0, vol=None, pan=None, pitch=None, default_pan=None):
    return dict(name=name, smp=smp, nna=nna, dct=dct, dca=dca, fade=fade, vol=vol, pan=pan, pitch=pitch, default_pan=default_pan)


def pack_envelope(e):
    if e is None:
        return bytes([0, 2, 0, 0, 0, 0]) + struct.pack('<bHbH', 0, 0, 0, 10) + bytes(69) + b'\0'
    flags = 1 | (2 if e['loop'] else 0) | (4 if e['sustain'] else 0)
    out = bytes([flags, len(e['nodes']), *(e['loop'] or (0, 0)), *(e['sustain'] or (0, 0))])
    for tick, value in e['nodes'] + [(0, 0)] * (25 - len(e['nodes'])):
        out += struct.pack('<bH', value, tick)
    return out + b'\0'


def write_it(title, orders, patterns, instruments, samples, macros, pans, volumes, speed, tempo):
    order_bytes = bytes(orders + [255])
    out = b'IMPM' + title.encode().ljust(26, b'\0') + struct.pack('<H', 0x1004)
    # stereo, instruments, linear slides, macros in the file
    out += struct.pack('<8H', len(order_bytes), len(instruments), len(samples), len(patterns), 0x0214, 0x0214, 0x8D, 8)
    out += bytes([128, 48, speed, tempo, 128, 0]) + bytes(10)
    out += bytes(pans + [32 | 128] * (64 - len(pans))) + bytes(volumes + [64] * (64 - len(volumes))) + order_bytes
    midi = b''.join(macros.get(i, '').encode().ljust(32, b'\0') for i in range(-9, 144))
    pos = len(out) + 4 * (len(instruments) + len(samples) + len(patterns)) + len(midi)
    blobs, offsets = [], []

    def add(blob):
        nonlocal pos
        offsets.append(pos)
        blobs.append(blob)
        pos += len(blob)

    for i in instruments:
        blob = b'IMPI' + bytes(13) + bytes([i['nna'], i['dct'], i['dca']])
        blob += struct.pack('<HbB', i['fade'], 0, 60) + bytes([128, 160 if i['default_pan'] is None else i['default_pan'], 0, 0])
        blob += struct.pack('<HBB', 0x0214, 1, 0) + i['name'].encode().ljust(26, b'\0') + bytes(6)
        for n in range(120):
            blob += bytes([n, i['smp']])
        add(blob + pack_envelope(i['vol']) + pack_envelope(i['pan']) + pack_envelope(i['pitch']) + bytes(4))
    data_at = pos + 80 * len(samples)
    pcm = b''
    for s in samples:
        flags = 3 | (0x10 if s['loop'] else 0) | (0x20 if s['sustain'] else 0)
        blob = b'IMPS' + bytes(13) + bytes([64, flags, s['volume']]) + s['name'].encode().ljust(26, b'\0') + bytes([1, 32])
        blob += struct.pack('<7I', len(s['pcm']), *(s['loop'] or (0, 0)), s['rate'], *(s['sustain'] or (0, 0)), data_at + len(pcm))
        add(blob + bytes(4))
        pcm += struct.pack('<%dh' % len(s['pcm']), *s['pcm'])
    pos += len(pcm)
    blobs.append(pcm)
    for rows, cells in patterns:
        data = b''
        for r in range(rows):
            for (row, c), (note, ins, vol, fx, par) in sorted(cells.items()):
                if row != r:
                    continue
                mask = (note is not None) | (2 if ins else 0) | (4 if vol is not None else 0) | (8 if fx else 0)
                data += bytes([0x81 + c, mask])
                data += b''.join(bytes([v]) for v, on in ((note, note is not None), (ins, ins), (vol, vol is not None)) if on)
                if fx:
                    data += bytes([ord(fx) - 64, par])
            data += b'\0'
        add(struct.pack('<HHI', len(data), rows, 0) + data)
    out += b''.join(struct.pack('<I', o) for o in offsets) + midi
    return out + b''.join(blobs)


PLUCK, PAD, BASS, LEAD, BELL, MOD, KICK, SNARE, HAT = range(1, 10)
# pattern channels
ARP, ECHO, CHORD, LOW, DRUM, HATS, TUNE, SWING, RING = range(9)
OFF, CUT = 255, 254

C3, C4, C5, C6 = 36, 48, 60, 72
# A minor, F, C, G: bass note, chord, and the notes the arpeggio walks through
CHORDS = [
    (C3 + 9, [C4 + 9, C5 + 4, C5 + 9, C6 + 0], [C5 + 9, C6 + 0, C6 + 4, C6 + 7, C6 + 4, C6 + 0, C5 + 11, C6 + 0]),
    (C3 + 5, [C4 + 5, C5 + 0, C5 + 9, C6 + 0], [C5 + 5, C5 + 9, C6 + 0, C6 + 7, C6 + 0, C5 + 9, C5 + 7, C5 + 9]),
    (C3 + 0, [C4 + 7, C5 + 4, C5 + 7, C6 + 4], [C5 + 7, C6 + 0, C6 + 4, C6 + 11, C6 + 4, C6 + 0, C5 + 7, C6 + 0]),
    (C3 + 7, [C4 + 7, C4 + 11, C5 + 7, C6 + 2], [C5 + 7, C5 + 11, C6 + 2, C6 + 9, C6 + 2, C5 + 11, C5 + 9, C5 + 11]),
]
# (row over the four bars, note, length)
MELODY = [(0, C6 + 4, 6), (8, C6 + 2, 3), (12, C6 + 0, 7), (20, C5 + 9, 3), (24, C6 + 0, 12), (40, C6 + 4, 3), (44, C6 + 7, 7), (52, C6 + 4, 3), (56, C6 + 2, 8)]
MELODY2 = [(0, C6 + 9, 6), (8, C6 + 7, 3), (12, C6 + 4, 7), (20, C6 + 0, 3), (24, C6 + 5, 12), (40, C6 + 4, 3), (44, C6 + 2, 7), (52, C6 + 0, 3), (56, C5 + 11, 8)]


def pattern(arp=True, chords=True, bass=True, drums=0, tune=None, bell=False, setup=False, end=False):
    cells = {}

    def put(row, ch, note=None, ins=0, vol=None, fx=None, par=0):
        assert (row, ch) not in cells, (row, ch)
        cells[(row, ch)] = (note, ins, vol, fx, par)

    for bar, (root, chord, walk) in enumerate(CHORDS):
        at = bar * 16
        if arp:
            for i in range(16):
                if i % 2 == 0 or i in (3, 11):
                    note = walk[(i * 5 // 2) % 8]
                    send = setup and at + i == 0
                    put(at + i, ARP, note, PLUCK, 52 if i % 4 == 0 else 38, 'Z' if send else None, 0x82)
                    if at + i + 3 < 64:
                        send = setup and at + i == 0
                        put(at + i + 3, ECHO, note, PLUCK, 20, 'Z' if send else None, 0x82)
        if chords:
            # one channel: each note leaves the one before it ringing
            for i, note in enumerate(chord):
                put(at + i, CHORD, note, PAD, 44, 'Z' if setup and at + i == 0 else None, 0x82)
            put(at + 14, CHORD, None, 0, None, 'S', 0x72)
        if bass:
            for i, n in ((0, 0), (6, 0), (8, 12), (11, 7), (14, 0)):
                if i == 14:
                    put(at + i, LOW, root + 12, BASS, 44, 'G', 0x60)
                else:
                    put(at + i, LOW, root + n, BASS, 56)
        if drums:
            for i in (0, 6, 10) if drums > 1 else (0, 8):
                put(at + i, DRUM, C5, KICK, 64)
            if drums > 1:
                put(at + 4, DRUM, C5, SNARE, 50)
                put(at + 12, DRUM, C5, SNARE, 54)
                if bar == 3:
                    put(at + 14, DRUM, C5, SNARE, 34, 'Q', 0x03)
            for i in range(0, 16, 2):
                # SF1's parameter is the decay: long for an open hat
                put(at + i, HATS, C5, HAT, 34 if i % 4 else 22, 'Z', 0x0B if i == 14 else 0x08)
        if bell:
            for i, n in ((2, chord[3]), (10, chord[2])):
                put(at + i, SWING, n + 12, MOD, 64)
                put(at + i, RING, n, BELL, 40, 'Z', 0x81)
    if not tune:
        put(0, TUNE, OFF)  # the last note of the melody lasts until the next pattern
    for row, note, length in tune or []:
        put(row, TUNE, note, LEAD, 46, 'Z' if row == 0 else None, 0x82)
        if length > 6:
            for r in range(row + 4, row + length):
                put(r, TUNE, None, 0, None, 'H', 0x53 if r == row + 4 else 0)
        if row + length < 64:
            put(row + length, TUNE, OFF)
    if setup:
        put(1, HATS, None, 0, None, 'S', 0xF1)
        if (0, HATS) not in cells:
            put(0, HATS, None, 0, None, 'Z', 0x80)
    if end:
        for ch in (ARP, ECHO, CHORD, LOW, TUNE):
            for row in range(52, 64):
                cells.pop((row, ch), None)
    return 64, cells


def main():
    pluck_pcm, n = pluck(261.6256, 1.1)
    pad_pcm, pad_freq = pad()
    bass_pcm, bass_freq = bass()
    lead_pcm, lead_freq, lead_loop = lead()
    bell_pcm, bell_freq = bell()
    samples = [
        sample('Karplus pluck', pluck_pcm, c5(RATE / (n - 0.5)), 60),
        sample('three saws', pad_pcm, c5(pad_freq * 1.0), 48, (0, len(pad_pcm))),
        sample('bass', bass_pcm, c5(bass_freq), 64, (0, len(bass_pcm))),
        sample('lead', lead_pcm, c5(lead_freq), 56, None, lead_loop),
        sample('sine', bell_pcm, c5(bell_freq), 64, (0, len(bell_pcm))),
        sample('kick', kick(), RATE),
        sample('snare', snare(), RATE),
    ]
    instruments = [
        instrument('pluck', 1, nna=1, dct=1, dca=0, fade=64, pan=env([(0, -10), (48, 10), (96, -10)], loop=(0, 2))),
        instrument('pad', 2, nna=1, fade=10, vol=env([(0, 0), (40, 64), (120, 44)])),
        instrument('bass', 3, vol=env([(0, 64), (8, 50), (60, 30), (72, 0)]), fade=256),
        instrument('lead', 4, nna=2, fade=48, pitch=env([(0, -4), (4, 0), (5, 0)])),
        instrument('bell', 5, nna=0, vol=env([(0, 64), (12, 34), (60, 8), (90, 0)]), fade=64, default_pan=46),
        # silent, but what it plays still bends the channel to its right
        instrument('bell modulator', 5, nna=0, vol=env([(0, 64), (40, 12), (90, 0)]), fade=64),
        instrument('kick', 6),
        instrument('snare', 7),
        instrument('hat', 5, vol=env([(0, 64), (30, 0)]), default_pan=24),
    ]
    macros = {
        1: 'F07D07zF7',  # SF1: decay of the hardware ADSR
        16: 'F07D013C0501060007080800F7',  # Z80: noise, hardware ADSR
        17: 'F07D02010301F7',  # Z81: pitch modulated by the channel on the left, reverb
        18: 'F07D0301F7',  # Z82: reverb
    }
    patterns = [
        pattern(bass=False, setup=True),
        pattern(drums=1),
        pattern(drums=2, tune=MELODY),
        pattern(drums=2, tune=MELODY2),
        pattern(chords=False, drums=1, bell=True),
        pattern(drums=2, bell=True, tune=MELODY),
        pattern(bass=False, bell=True, end=True),
    ]
    orders = [0, 1, 2, 3, 4, 5, 3, 6]
    pans = [22, 44, 32, 32, 32, 32, 36, 32, 32]
    volumes = [64, 64, 64, 64, 64, 64, 64, 0, 64]
    with open(sys.argv[1], 'wb') as f:
        f.write(write_it('Fused Quartz', orders, patterns, instruments, samples, macros, pans, volumes, 6, 112))


main()
