#!/usr/bin/env python3
"""Generates cases.s: every instruction sequence bus-timing.c times.

A case is a body, repeated `reps` times, and the way it runs:
  warm    from the i-cache, every line already in it
  cold    through KSEG0 right after an i-cache flush, so each line is a miss
  unc     through KSEG1
  iso     through KSEG1 with SR.IsC set around the body, and an i-cache flush right after

gen.py --check exits non-zero when cases.s is not what it would write.
"""
import json
import os
import sys

CASES = []
MAXW = 860


def words(body):
    return sum(int(l.split('*')[1]) if '*' in l else 1 for l in split(body))


def split(body):
    return [l.strip() for l in body.split(';') if l.strip()]


def case(name, body, mode='warm', reps=None, rom=0, off=0):
    n = words(body)
    if reps is None:
        reps = max(1, min(32, MAXW // n))
    CASES.append(dict(name=name, body=body, mode=mode, reps=reps, rom=rom, off=off, words=n))


# Data targets: register base and a load/store pair that is harmless there.
#   a0 RAM cached, t8 RAM uncached, a1 scratchpad, a2 I/O through KSEG1, t9 I/O through KUSEG, a3 BIOS ROM
def nops(n):
    return 'nop*%d' % n if n else ''


USE = 'addu t1,t0,t0'

# --- instruction issue out of the i-cache
case('nop', 'nop*16', reps=32)
case('alu', 'addu t1,t0,t0; addiu t2,t1,1; sll t3,t2,2; lui t4,1', reps=64)
case('branch-taken', 'b 1f; nop; nop; nop; 1:')
case('branch-not', 'bne zero,zero,1f; nop; 1: nop; nop')
case('branch-taken-next', 'b 1f; nop; 1: nop; nop')
case('jalr', 'bal 1f; nop; nop; nop; 1:')

# --- line fills: straight code, and code that enters a line at word w and leaves it early
for n in (4, 16, 64, 128, 200):
    case('fill-line-n%d' % n, 'nop*4', 'cold', reps=n)
case('fill-line-off1', 'nop*4', 'cold', reps=64, off=1)
case('fill-line-off2', 'nop*4', 'cold', reps=64, off=2)
case('fill-line-off3', 'nop*4', 'cold', reps=64, off=3)
# word 0, delay slot in word 1, words 2 and 3 fetched for nothing; target is the next line
case('fill-w0-use2', 'b 1f; nop; nop; nop; 1:', 'cold', reps=64)
case('fill-w0-use3', 'nop; b 1f; nop; nop; 1:', 'cold', reps=64)
# enter at word w, run to the end of the line, then on to word w of the line after next's start
case('fill-w1', 'nop; nop; b 1f; nop; nop; 1:', 'cold', reps=12, off=1)
for w in range(4):
    # each rep: 8 words. enter at word w of line A, branch at once to word w of the next rep
    body = 'b 1f; nop; nop*6; 1:'
    case('fill-enter-w%d' % w, body, 'cold', reps=64, off=w)
for w in range(3):
    body = 'nop; b 1f; nop; nop*5; 1:'
    case('fill-enter2-w%d' % w, body, 'cold', reps=64, off=w)
for k in (1, 2, 3):
    # a taken branch to a word further along in the line still being filled
    case('fill-skip-%d' % k, 'b 1f; nop; nop*%d; 1: nop*%d' % (k, 6 - k), 'cold', reps=64)
# a loop crossing back into its own line while the line fills
case('fill-mult', 'mult t0,t0; mflo t1; nop; nop', 'cold', reps=64)

# --- uncached instruction fetch
for n in (16, 64, 255):
    case('unc-nop-n%d' % n, 'nop', 'unc', reps=n)
case('unc-nop-off1', 'nop', 'unc', reps=64, off=1)
case('unc-branch', 'b 1f; nop; nop; nop; 1:', 'unc', reps=32)
case('unc-mult', 'mult t0,t0; mflo t1', 'unc', reps=32)
for n in range(0, 6):
    case('unc-lw-ram-s%d' % n, 'lw t0,0(t8);' + nops(n), 'unc', reps=32)
    case('unc-sw-ram-s%d' % n, 'sw t0,0(t8);' + nops(n), 'unc', reps=32)
for n in range(0, 4):
    case('unc-lw-ram-use-s%d' % n, 'lw t0,0(t8); nop;' + nops(n) + ';' + USE, 'unc', reps=32)
    case('unc-lw-io-s%d' % n, 'lw t0,0x70(a2);' + nops(n), 'unc', reps=32)
    case('unc-sw-io-s%d' % n, 'sw zero,0x128(a2);' + nops(n), 'unc', reps=32)
    case('unc-lw-spad-s%d' % n, 'lw t0,0(a1);' + nops(n), 'unc', reps=32)
    case('unc-sw-spad-s%d' % n, 'sw t0,0(a1);' + nops(n), 'unc', reps=32)
case('unc-lw-rom', 'lw t0,0(a3); nop', 'unc', reps=16)
case('unc-lbu-ram', 'lbu t0,1(t8); nop', 'unc', reps=32)

# --- loads: spacing and use, one line per target
LOADS = [('ram', 'lw t0,0(a0)'), ('io', 'lw t0,0x70(a2)'), ('spad', 'lw t0,0(a1)'), ('rom', 'lw t0,0(a3)')]
for t, l in LOADS:
    for s in (0, 1, 2, 3, 4, 5, 6, 8):
        case('ld-%s-s%d' % (t, s), l + ';' + nops(s), reps=16)
    for k in (1, 2, 3, 4, 5, 6, 7, 8):
        case('ld-%s-use%d' % (t, k), l + ';' + nops(k - 1) + ';' + USE + ';' + nops(24 - k), reps=8)
for t, l in (('ram-lbu', 'lbu t0,1(a0)'), ('ram-lhu', 'lhu t0,2(a0)'), ('rom-lbu', 'lbu t0,1(a3)'),
             ('rom-lhu', 'lhu t0,2(a3)'), ('io-lhu', 'lhu t0,0x70(a2)'),
             ('kuseg-io', 'lw t0,0x70(t9)'), ('gpustat', 'lw t0,0x814(a2)'), ('spu-lhu', 'lhu t0,0xd80(a2)'),
             ('spu-lw', 'lw t0,0xd80(a2)'), ('cd-lbu', 'lbu t0,0x800(a2)'),
             ('ram-lwl', 'lwl t0,3(a0)'), ('ram-lwr', 'lwr t0,0(a0)'), ('ram-lwc2', 'lwc2 $0,0(a0)'),
             ('spad-lwc2', 'lwc2 $0,0(a1)')):
    case('ld-%s-s0' % t, l, reps=16)
    case('ld-%s-s24' % t, l + ';nop*24', reps=8)
for t, l in (('ram-lbu', 'lbu t0,1(a0)'), ('rom-lhu', 'lhu t0,2(a3)'), ('spu-lhu', 'lhu t0,0xd80(a2)'),
             ('spu-lw', 'lw t0,0xd80(a2)')):
    case('ld-%s-use2' % t, l + '; nop;' + USE + ';nop*40', reps=8)
case('ld-ram-pair-lwlr', 'lwl t0,4(a0); lwr t0,1(a0); nop*16', reps=16)
case('ld-ram-pair-lwlr-use', 'lwl t0,4(a0); lwr t0,1(a0); nop; ' + USE + '; nop*16', reps=16)
case('ld-ram-seq4', 'lw t0,0(a0); lw t1,4(a0); lw t2,8(a0); lw t3,12(a0); nop*12', reps=16)
case('ld-ram-chase', 'sw a0,0(a0); nop*12; lw t0,0(a0); nop; lw t1,4(t0); nop; addu t2,t1,t1; nop*12', reps=8)

# what follows a load: another target, a branch, a multiplier stall, a store
OPS = {'ram': 'lw t2,4(a0)', 'io': 'lw t2,0x70(a2)', 'spad': 'lw t2,4(a1)'}
for a in ('ram', 'io'):
    la = dict(LOADS)[a]
    for b in OPS:
        if a == b:
            continue
        for s in (0, 1, 2, 3, 4, 6):
            case('ld-%s-then-%s-s%d' % (a, b, s), la + ';' + nops(s) + ';' + OPS[b] + ';nop*16', reps=16)
for s in range(0, 9):
    case('ld-ram-then-swspad-s%d' % s, 'lw t0,0(a0);' + nops(s) + '; sw t2,4(a1); nop*16', reps=16)
    case('ld-ram-then-swram-s%d' % s, 'lw t0,0(a0);' + nops(s) + '; sw t2,4(a0); nop*16', reps=16)
case('ld-ram-store-it', 'lw t0,0(a0); nop; sw t0,4(a0); nop*16', reps=16)
case('ld-ram-store-it-spad', 'lw t0,0(a0); nop; sw t0,4(a1); nop*16', reps=16)
for n in (0, 1, 2, 3, 4):
    # the multiplier stall counts as time for the load too, or it does not
    case('ld-ram-mflo-use-n%d' % n, 'mult t3,t3;' + nops(n) + '; lw t0,0(a0); mflo t4; nop;' + USE + ';nop*16', reps=16)
case('mflo-only', 'mult t3,t3; nop; mflo t4; nop; addu t1,t1,t1; nop*16', reps=16)
case('ld-ram-branch', 'lw t0,0(a0); b 1f; nop; 1: nop*14', reps=16)
case('ld-ram-branch-on', 'lw t0,0(a0); nop; beq t0,t0,1f; nop; 1: nop*14', reps=16)
case('ld-ram-same-reg', 'lw t0,0(a0); lw t0,4(a0); nop*16', reps=16)
case('ld-ram-overwrite', 'lw t0,0(a0); addiu t0,zero,1; addu t1,t0,t0; nop*16', reps=16)
case('ld-ram-overwrite2', 'lw t0,0(a0); nop; addiu t0,zero,1; addu t1,t0,t0; nop*16', reps=16)
case('ld-zero-use', 'lw zero,0(a0); nop; addu t1,zero,zero; nop*16', reps=16)
case('mfc2-use', 'mfc2 t0,$0; nop; addu t1,t0,t0; nop*4', reps=16)
case('mfc0-use', 'mfc0 t0,$12; nop; addu t1,t0,t0; nop*4', reps=16)

# --- stores: n in a row then room to drain, sustained, and by target
STORES = [('ram', 'sw t0,%d(a0)', 4), ('ramu', 'sw t0,%d(t8)', 4), ('spad', 'sw t0,%d(a1)', 4),
          ('io', 'sw zero,0x128(a2)', 0), ('kio', 'sw zero,0x128(t9)', 0),
          ('gp0', 'sw zero,0x810(a2)', 0), ('kgp0', 'sw zero,0x810(t9)', 0),
          ('spu16', 'sh zero,0xc08(a2)', 0), ('spu32', 'sw zero,0xc08(a2)', 0), ('kspu16', 'sh zero,0xc08(t9)', 0),
          ('cd8', 'sb zero,0x800(a2)', 0), ('kcd8', 'sb zero,0x800(t9)', 0)]
for t, s, inc in STORES:
    for n in (1, 2, 3, 4, 5, 6, 7, 8):
        body = ';'.join(s % (inc * i) if '%d' in s else s for i in range(n))
        pad = 24 if t in ('ram', 'ramu', 'spad', 'io', 'kio', 'gp0', 'kgp0') else 48
        case('st-%s-n%d' % (t, n), body + ';nop*%d' % pad, reps=8)
    case('st-%s-stream' % t, ';'.join(s % (inc * i) if '%d' in s else s for i in range(16)), reps=4)
    for sp in (1, 2, 3, 4):
        case('st-%s-sp%d' % (t, sp), (s % 0 if '%d' in s else s) + ';' + nops(sp), reps=32)
case('st-ram-sb', 'sb t0,1(a0)', reps=32)
case('st-ram-sh', 'sh t0,2(a0)', reps=32)
case('st-ram-rows', 'sw t0,0(a0); sw t0,0x400(a0)', reps=16)
case('st-ram-swl', 'swl t0,1(a0)', reps=32)
case('st-ram-swc2', 'swc2 $0,0(a0)', reps=16)

# --- a load behind stores: same block, another block, another target
for n in (1, 2, 3, 4, 5, 6):
    st = ';'.join('sw t2,%d(a0)' % (4 * i) for i in range(n))
    for t, l in (('same', 'lw t0,0(a0)'), ('near', 'lw t0,0x20(a0)'), ('far', 'lw t0,0x200(a0)'), ('io', 'lw t0,0x70(a2)'),
                 ('spad', 'lw t0,0(a1)'), ('rom', 'lw t0,0(a3)'), ('faru', 'lw t0,0x200(t8)')):
        case('st%d-ld-%s' % (n, t), st + ';' + l + '; nop;' + USE + '; nop*24', reps=8)
for s in (0, 1, 2, 3, 4, 5, 6):
    case('st-s%d-ld-far' % s, 'sw t2,0(a0);' + nops(s) + ';lw t0,0x200(a0); nop;' + USE + '; nop*16', reps=16)
    case('st-s%d-ld-same' % s, 'sw t2,0(a0);' + nops(s) + ';lw t0,0(a0); nop;' + USE + '; nop*16', reps=16)
for t, s in (('kspu16', 'sh zero,0xc08(t9)'), ('spu16', 'sh zero,0xc08(a2)'), ('kio', 'sw zero,0x128(t9)'), ('kgp0', 'sw zero,0x810(t9)')):
    for t2, l in (('ram', 'lw t0,0(a0)'), ('io', 'lw t0,0x70(a2)'), ('spad', 'lw t0,0(a1)')):
        case('st-%s-ld-%s' % (t, t2), s + ';' + l + '; nop;' + USE + ';nop*48', reps=8)
case('copy-1', 'lw t0,0(a0); nop; sw t0,0x100(a0)', reps=32)
case('copy-4', 'lw t0,0(a0); lw t1,4(a0); lw t2,8(a0); lw t3,12(a0); sw t0,0x100(a0); sw t1,0x104(a0); sw t2,0x108(a0); sw t3,0x10c(a0)')
case('rmw', 'lw t0,0(a0); nop; addiu t0,t0,1; sw t0,0(a0)', reps=32)

# --- fills against the data side
for w in range(4):
    p, q = ('nop*%d;' % w if w else ''), (';nop*%d' % (3 - w) if w < 3 else '')
    case('cold-ld-w%d' % w, p + 'lw t0,0(a0)' + q, 'cold', reps=64)
    case('cold-ldio-w%d' % w, p + 'lw t0,0x70(a2)' + q, 'cold', reps=64)
    case('cold-ldspad-w%d' % w, p + 'lw t0,0(a1)' + q, 'cold', reps=64)
    case('cold-st-w%d' % w, p + 'sw t0,0(a0)' + q, 'cold', reps=64)
    case('cold-stspad-w%d' % w, p + 'sw t0,0(a1)' + q, 'cold', reps=64)
    case('cold-stio-w%d' % w, p + 'sw zero,0x128(a2)' + q, 'cold', reps=64)
case('cold-ld-use', 'lw t0,0(a0); nop; addu t1,t0,t0; nop', 'cold', reps=64)
case('cold-ld2', 'lw t0,0(a0); lw t1,4(a0); nop; nop', 'cold', reps=64)
case('cold-ld4', 'lw t0,0(a0); lw t1,4(a0); lw t2,8(a0); lw t3,12(a0)', 'cold', reps=64)
case('cold-st2', 'sw t0,0(a0); sw t1,4(a0); nop; nop', 'cold', reps=64)
case('cold-st4', 'sw t0,0(a0); sw t1,4(a0); sw t2,8(a0); sw t3,12(a0)', 'cold', reps=64)
case('cold-copy', 'lw t0,0(a0); nop; sw t0,0x100(a0); nop', 'cold', reps=64)
case('cold-ldrom', 'lw t0,0(a3); nop*3', 'cold', reps=32)
case('cold-ld-fillw3', 'lw t0,0(a0); b 1f; nop; nop; 1:', 'cold', reps=64)

# --- code in the BIOS ROM: a call to a `jr ra; nop` found at word w of a line
for w in range(4):
    case('rom-unc-w%d' % w, 'jalr t5; nop', 'warm', reps=1, rom=1 + w)
    case('rom-cached-w%d' % w, 'jalr t6; nop', 'cold', reps=1, rom=1 + w)
    case('rom-resident-w%d' % w, 'jalr t6; nop', 'warm', reps=1, rom=1 + w)

for w in range(4):
    kuseg = 'sll t4,t6,3; srl t4,t4,3; '
    case('rom-kuseg-cached-w%d' % w, kuseg + 'jalr t4; nop', 'cold', reps=1, rom=1 + w)
    case('rom-kuseg-resident-w%d' % w, kuseg + 'jalr t4; nop', 'warm', reps=1, rom=1 + w)

# --- loads and stores that SR.IsC sends into the i-cache, against the same number of nops
ISO_ON = 'mfc0 t4,$12; lui t1,1; or t1,t1,t4; mtc0 t1,$12; nop*4;'
ISO_OFF = ';nop*4; mtc0 t4,$12; nop*4'


def iso(name, body):
    case('iso-' + name, ISO_ON + body + ISO_OFF, 'iso', reps=1)


iso('nop', 'nop*16')
for t, base in (('ram', 'a0'), ('ramu', 't8')):
    iso('sw-' + t, ';'.join('sw zero,%d(%s)' % (0x120 + 4 * i, base) for i in range(16)))
for t, base in (('ram', 'a0'), ('kio', 't9')):
    iso('lw-' + t, ';'.join('lw t0,%d(%s)' % (0x120 + 4 * i, base) for i in range(16)))
iso('sb-ram', ';'.join('sb zero,%d(a0)' % i for i in range(16)))
iso('nop-use', ';'.join(['nop; nop;' + USE] * 5) + ';nop')
iso('lw-ram-use', ';'.join(['lw t0,0(a0); nop;' + USE] * 5) + ';nop')

MODES = {'warm': 0, 'cold': 1, 'unc': 2, 'iso': 3}
# expected.json: the median over the five consoles, and whether all five agreed on it.
EXPECTED = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'expected.json')))


def render():
    out = ['/* Generated by gen.py. */', '    .set noreorder', '    .set noat', '    .set nomacro',
           '    .section .rodata.cases, "a", @progbits', '    .align 2']
    for i, c in enumerate(CASES):
        out.append('body%d:' % i)
        for l in split(c['body']):
            label = ''
            if l[:2] == '1:':
                label, l = '1:', l[2:].strip()
                out.append('1:')
                if not l:
                    continue
            if '*' in l:
                op, n = l.split('*')
                out.append('    .rept %s\n    %s\n    .endr' % (n, op.strip()))
            else:
                out.append('    ' + fix(l))
    out += ['bodyEnd:', '    .global g_cases', '    .align 2', 'g_cases:']
    for i, c in enumerate(CASES):
        nxt = 'body%d' % (i + 1) if i + 1 < len(CASES) else 'bodyEnd'
        out.append('    .word name%d, body%d, (%s - body%d) / 4' % (i, i, nxt, i))
        out.append('    .byte %d, %d, %d, %d' % (c['reps'], MODES[c['mode']], c['rom'], c['off']))
        expected, stable = EXPECTED[c['name']]
        out.append('    .word %d' % expected)
        out.append('    .byte %d' % (1 if stable else 0))
    out += ['    .global g_caseCount', 'g_caseCount: .word %d' % len(CASES)]
    for i, c in enumerate(CASES):
        out.append('name%d: .asciz "%s"' % (i, c['name']))
    return '\n'.join(out) + '\n'


def fix(l):
    import re
    l = re.sub(r'\b(zero|ra|[atv]\d)\b', r'$\1', l)
    return l


if __name__ == '__main__':
    path = __file__.rsplit('/', 1)[0] + '/cases.s' if '/' in __file__ else 'cases.s'
    text = render()
    if '--check' in sys.argv:
        sys.exit(open(path).read() != text)
    for c in CASES:
        assert c['words'] * c['reps'] <= 900 or c['mode'] != 'warm', c['name']
        assert c['reps'] < 256 or c['mode'] == 'unc', c['name']
    open(path, 'w').write(text)
    print(len(CASES), 'cases')
