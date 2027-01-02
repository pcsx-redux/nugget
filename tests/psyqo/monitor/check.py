#!/usr/bin/env python3
# Runs monitor-test.ps-exe in PCSX-Redux, over its SIO1 server, and is the host
# of the monitor inside it:
#   check.py [options] <pcsx-redux or its AppRun> <openbios.bin> [case...]
#   check.py --configure CONFIG FILE   writes the program for one case, for a console
# PCDRV is off in the emulator, so every call goes to the program's own handler.
# With --psxmon, psxmon is the host instead, and starts the program through the
# resident monitor.
import argparse
import concurrent.futures
import os
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, '..', '..', '..')
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(ROOT, 'monitor', 'tests', 'protocol'))
from protocol import *  # noqa: E402,F403

EXE = os.path.join(HERE, 'monitor-test.ps-exe')
SP, S0, S1, T0, T9 = 29, 16, 17, 8, 25
CAP_VRAM = 0x20
READ_VRAM, GET_DISPLAY = 0x0e, 0x0f
SIZE = 20001
PATTERN = bytes((i * i) >> 3 & 0xff for i in range(SIZE))
OPS = {0x101: 'init', 0x102: 'creat', 0x103: 'open', 0x104: 'close', 0x105: 'read', 0x106: 'write', 0x107: 'lseek'}


def symbols():
    """name -> address, from the ELF's symbol table."""
    elf = open(EXE.replace('.ps-exe', '.elf'), 'rb').read()
    shoff, = struct.unpack_from('<I', elf, 0x20)
    shentsize, shnum = struct.unpack_from('<2H', elf, 0x2e)
    sections = [struct.unpack_from('<10I', elf, shoff + i * shentsize) for i in range(shnum)]
    table = next(s for s in sections if s[1] == 2)
    names = sections[table[6]][4]
    found = {}
    for off in range(table[4], table[4] + table[5], 16):
        name, value = struct.unpack_from('<2I', elf, off)
        end = elf.index(b'\0', names + name)
        found[elf[names + name:end].decode()] = value
    return found


def configure(config, path):
    """Write the program with another configuration to path."""
    with open(EXE, 'rb') as f:
        exe = f.read()
    marker = b'MONITOR-CONFIG='
    assert exe.count(marker) == 1
    at = exe.index(marker) + len(marker)
    config = config.encode() + b'\0'
    assert len(config) <= 32 - len(marker)
    with open(path, 'wb') as f:
        f.write(exe[:at] + config + exe[at + len(config):])
    return path


class Emulator:
    """The emulator running a ps-exe, with its SIO1 server on self.port."""

    running = set()

    def __init__(self, args, home, exe):
        with socket.socket() as s:
            s.bind(('127.0.0.1', 0))
            self.port = s.getsockname()[1]
        # Raw bytes on SIO1, and no pause on the faults that are the program's.
        with open(os.path.join(home, 'pcsx.json'), 'w') as f:
            f.write('{"emulator": {"Debug": {"SIO1Server": true, "SIO1ServerPort": %d, "SIO1Mode": 1, '
                    '"FirstChanceException": 0}}}' % self.port)
        self.log = open(os.path.join(home, 'log'), 'wb')
        command = [args.emulator, '-no-ui', '-stdout', '-portable', home, args.cpu, '-no-pcdrv', '-bios', args.bios,
                   '-loadexe', exe, '-run']
        self.process = subprocess.Popen(command, env=dict(os.environ, HOME=home), stdin=subprocess.DEVNULL,
                                        stdout=self.log, stderr=subprocess.STDOUT, start_new_session=True)
        self.running.add(self)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        # Killed outright, it leaves the 8 MB of its RAM in /dev/shm, and a container has room for eight of those.
        self.process.terminate()
        try:
            self.process.wait(10)
        except subprocess.TimeoutExpired:
            pass
        self.kill()
        self.running.discard(self)
        self.process.wait()
        self.log.close()

    def kill(self):
        try:
            os.killpg(self.process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass


class Host(Monitor):
    """Serves the program's PCDRV calls from memory."""

    def __init__(self, link, args, log):
        super().__init__(link, args)
        self.files = {}
        self.fds = {}
        self.calls = []
        self.log = log

    def emulator_log(self, want, seconds=20):
        """Wait for a text in what the emulator prints, printf included, and return it all."""
        limit = time.monotonic() + seconds
        while True:
            with open(self.log, 'rb') as f:
                text = f.read().decode('latin-1')
            if want in text or time.monotonic() > limit:
                return text
            time.sleep(0.2)

    def text(self):
        return self.console.decode('latin-1')

    def call(self, op, regs):
        a0, a1, a2, a3 = regs[A0:A0 + 4]
        if op == 'init':
            return 0
        if op in ('creat', 'open'):
            name = self.read(a0, 256).split(b'\0')[0].decode()
            if op == 'creat':
                self.files[name] = bytearray()
            if name not in self.files:
                return -1
            self.fds[len(self.fds) + 3] = [name, 0]
            return len(self.fds) + 2
        fd = a0 if op in ('close', 'lseek') else a1
        if fd not in self.fds:
            return -1
        if op == 'close':
            del self.fds[fd]
            return 0
        file = self.files[self.fds[fd][0]]
        pos = self.fds[fd][1]
        if op == 'lseek':
            self.fds[fd][1] = a2 + (0, pos, len(file))[a3]
            return self.fds[fd][1]
        if op == 'read':
            data = bytes(file[pos:pos + a2])
            if data:
                self.write(a3, data)
        else:
            data = self.read(a3, a2) if a2 else b''
            file[pos:pos + len(data)] = data
        self.fds[fd][1] += len(data)
        return len(data)

    def result(self, op, value, epc):
        if op in ('init', 'close'):
            self.set_reg(V0, value & EXACT)
        else:
            self.set_reg(V0, 0)
            self.set_reg(V1, value & EXACT)
        self.cont(epc + 4)

    def next_break(self):
        """The next software break as (code1, code2, epc)."""
        words = self.expect(STOPPED, 'STOPPED', 60)
        reason, epc, insn = words[0], rd32(words, 1), rd32(words, 3)
        equal(reason, BREAKPOINT, 'reason')
        equal(insn & 0x3f, 0x0d, 'a break instruction')
        equal(self.read(epc, 4), struct.pack('<I', insn), 'the instruction at EPC')
        return insn >> 16 & 0x3ff, insn >> 6 & 0x3ff, epc

    def serve(self):
        """Serve PCDRV until the program exits, and return the code."""
        while True:
            code1, code2, epc = self.next_break()
            regs = self.regs()
            equal(regs[PC], epc, 'PC')
            if (code1, code2) == (4, 0):
                return regs[A0]
            equal(code1, 0, 'category')
            op = OPS[code2]
            self.calls.append(op)
            self.result(op, self.call(op, regs), epc)


CASES = []


def case(config, interpreter=False):
    def add(f):
        CASES.append((f, config, interpreter))
        return f
    return add


@case('dmcst:files')
def files(h, sym):
    """Every PCDRV call, 20001 bytes both ways, and the exit code"""
    equal(h.serve(), 0, 'exit code')
    equal(set(h.calls), set(OPS.values()), 'the calls made')
    equal(bytes(h.files['monitor-test.bin']), PATTERN, 'the file')
    check('WRONG' not in h.text(), h.text())
    equal(h.text().count('ok: '), 15, 'checks')


@case('tm9d:text')
def text(h, sym):
    """Console text without its zeros, an SIO1 left at its rate, and calls in another order"""
    equal(h.serve(), 0, 'exit code')
    check('printf -12 abc\nwrite with a zero\nputs\n' in h.text(), repr(h.text()))
    check('PSYQo Application' in h.text(), 'the text from before the first frame: ' + repr(h.text()))
    equal(h.read(0x1f80105e, 2), struct.pack('<H', 9), 'the SIO1 reload')


@case('dmt:exit')
def exit_code(h, sym):
    """PCexit, which stops again after CONT; no STOP capability without registerStop"""
    code1, code2, epc = h.next_break()
    for _ in range(2):
        equal((code1, code2), (4, 0), 'break')
        equal(h.regs()[A0], 42, 'exit code')
        equal(h.ping()[1] & CAP_STOP, 0, 'STOP capability')
        h.cont()
        equal(h.next_break(), (code1, code2, epc), 'the same break')


@case('dmst:registers')
def registers(h, sym):
    """GET_REGS and SET_REG: what is not reloaded is refused, what is reaches the program"""
    code1, code2, epc = h.next_break()
    equal((code1, code2), (0, 0x101), 'break')
    regs = h.regs()
    for reg, want in ((ZERO, 0), (T0, 0x11110008), (T9, 0x11110019), (S0, 0x11110010), (LO, 0x11110008),
                      (HI, 0x11110019), (BADVADDR, 0), (PC, epc)):
        equal(regs[reg], want, 'register %d' % reg)
    equal(regs[CAUSE] >> 2 & 0x1f, 9, 'ExcCode')
    for reg in (*range(S0, S0 + 8), 26, 27, 28, 30, SR, BADVADDR, CAUSE, 38, 0xffff):
        h.error(EBADREG, SET_REG, [reg, 0x5678, 0x1234], 'SET_REG %d' % reg)
    # Cause is read when the host asks, and an interrupt can have come up since: bits 8 to 15.
    after = h.regs()
    equal([r & ~0xff00 if i == CAUSE else r for i, r in enumerate(after)],
          [r & ~0xff00 if i == CAUSE else r for i, r in enumerate(regs)], 'REGS after the refused SET_REGs')
    h.set_reg(ZERO, 1)
    h.set_reg(T0, 0xcafe0008)
    h.set_reg(T9, 0xcafe0019)
    h.set_reg(LO, 0xcafe0021)
    h.set_reg(HI, 0xcafe0022)
    h.cont(epc + 4)
    equal(h.serve(), 0, 'exit code')
    check('t0 cafe0008 t9 cafe0019 s0 11110010 hi cafe0022 lo cafe0021\n' in h.text(), repr(h.text()))


@case('dmst:registers')
def errors(h, sym):
    """Bad addresses, lengths, checksums and commands, and the program goes on"""
    epc = h.next_break()[2]
    scratch = sym['g_scratch']
    ctrl = struct.unpack('<I', h.read(0x1f801060, 4))[0]
    low = ctrl >> 11 & 1
    window = 0x100000 << ((ctrl >> 8 & 2) | low)
    if ctrl & 0x400:
        window += 0x100000 << ((ctrl >> 7 & 2) | low)
    bad = [(0x80000000 + window, 4), (0x80000000 + window - 4, 8), (0x1f800400, 1), (0x1f8003ff, 2), (0xbf800000, 4),
           (0x1f801024, 4), (0x1f801064, 4), (0x1f801140, 4), (0x1f801804, 1), (0x1fc7ffff, 2), (0xbfc80000, 4),
           (0x20000000, 4), (0x60000000, 4), (0xc0000000, 4), (0xffffffff, 1),
           (scratch, 0xffffffff), (scratch, 0x80000000)]
    for addr, size in bad:
        h.error(EBADADDR, READ_MEM, u32(addr, size), 'READ_MEM %#x, %#x' % (addr, size))
    for addr, size in ((0, 16), (0x80000000 + window - 4, 4), (0xa0010000, 4), (0x1f8003fc, 4), (0x9f800000, 0x400),
                       (0x1f801070, 8), (0x1f801814, 4), (0xbfc7fffc, 4)):
        h.read(addr, size)
    equal(h.read(0xc0000000, 0), b'', 'READ_MEM of nothing')
    for addr in (0xbfc00000, 0x80000000 + window, 0xbf800000, 0xc0000000):
        h.error(EBADADDR, WRITE_MEM, u32(addr, 4) + pack(b'abcd'), 'WRITE_MEM %#x' % addr)
    h.write(scratch, b'\x11' * 16)
    h.error(ECKSUM, WRITE_MEM, u32(0xc0000000, 4) + pack(b'abcd'), ck=0)
    h.error(ECKSUM, WRITE_MEM, u32(scratch, 4) + pack(b'abcd'), ck=0)
    h.ack(WRITE_MEM, u32(scratch + 8, 100) + pack(b'yz'), 'payload short of len')
    h.ack(WRITE_MEM, u32(scratch + 4, 3) + pack(b'abcdefgh'), 'payload past len')
    equal(h.read(scratch, 16), b'abcdabc\x11yz' + b'\x11' * 6, 'memory')
    h.error(ECKSUM, PING, ck=1)
    h.error(ECKSUM, READ_MEM, u32(scratch, 4), ck=0)
    for count in range(4):
        h.error(EBADLEN, WRITE_MEM, [0] * count)
        h.error(EBADLEN, READ_MEM, [0] * count)
    h.error(EBADLEN, SET_REG, [V0, 1])
    h.error(EBADLEN, PING, [0] * 17)
    for type in (STEP, SET_BP, CLR_BP, RUN, SET_BAUD, READ_VRAM, GET_DISPLAY, 0x7f, WRITE_MEM | LZ4):
        h.error(EBADCMD, type, [0] * 6)
    h.send(STOP)
    h.silent(0.3, 'STOP while HALTED')
    # A frame that lost its end, as psxmon finishes it.
    h.link.write(struct.pack('<B3H', 0, 0x55aa, PING, MAX_LEN) + b'\0' * 8232)
    h.expect_error(ECKSUM, 'the frame the zeros finished')
    equal(h.ping()[1], CAP_STOP, 'capabilities')
    h.cont(epc + 4)
    equal(h.serve(), 0, 'exit code')


def crash(h, code, epc=None, bad=0):
    words = h.expect(STOPPED, 'STOPPED', 60)
    equal((words[0], rd32(words, 3), rd32(words, 5)), (FAULT, code, bad), 'reason, ExcCode, BadVaddr')
    regs = h.regs()
    equal(regs[PC], rd32(words, 1), 'PC')
    equal(regs[CAUSE] >> 2 & 0x1f, code, 'ExcCode in Cause')
    equal(regs[BADVADDR], bad, 'BadVaddr')
    h.error(EBADSTATE, CONT)
    h.error(EBADSTATE, SET_REG, [V0, 0, 0])
    h.read(regs[SP], 32)
    return regs


def on_screen(h):
    """GPUSTAT bits 16 to 22: is the display 640x480 interlaced, as only the crash screen sets it?"""
    stat, = struct.unpack('<I', h.read(0x1f801814, 4))
    return stat >> 17 & 3 == 3 and stat >> 22 & 1 == 1 and stat >> 19 & 1 == 1


@case('dmct:address', interpreter=True)
def fault(h, sym):
    """An address error is reported with the registers of the program"""
    regs = crash(h, 4, bad=sym['g_scratch'] + 1)
    equal(regs[S1], 0x11110011, 's1')
    equal(h.read(regs[PC], 4)[3] >> 2, 0x23, 'a lw at PC')
    check(not on_screen(h), 'a crash screen nobody asked for')


@case('ctdm:break')
def unhandled_break(h, sym):
    """So is a break without a handler"""
    regs = crash(h, 9)
    equal(h.read(regs[PC], 4), struct.pack('<I', brk(5, 3)), 'the break at PC')


@case('hcmdt:break')
def screen_first(h, sym):
    """installCrashHandler before registerCrashReport: a screen and a report"""
    crash(h, 9)
    check(on_screen(h), 'no crash screen')


@case('dmcth:address', interpreter=True)
def screen_last(h, sym):
    """installCrashHandler after registerCrashReport and the takeover: both too"""
    crash(h, 4, bad=sym['g_scratch'] + 1)
    check(on_screen(h), 'no crash screen')


@case('hdmt:address', interpreter=True)
def screen_alone(h, sym):
    """installCrashHandler without registerCrashReport, before the takeover: nothing on the link"""
    h.silent(3, 'a crash nobody reports')
    check('monitor-test' in h.text(), 'the program did not get to the crash')


@case('dmcst:interrupt')
def from_interrupt(h, sym):
    """PCDRV from an interrupt handler: a message, and the crash report"""
    regs = crash(h, 9)
    check(regs[SP] < 0x1000, 'sp %#x is not that of an interrupt handler' % regs[SP])
    check('PCDRV call from an interrupt handler\n' in h.text(), repr(h.text()))


@case('dmst:stop')
def stop(h, sym):
    """STOP between two frames, several times, with the program going on after CONT"""
    count = lambda: struct.unpack('<I', h.read(sym['g_frames'], 4))[0]
    start = time.monotonic()
    while 'monitor-test\n' not in h.text():
        check(time.monotonic() - start < 60, 'the program did not start')
        h.silent(0.5, 'a program that runs')
    last = 0
    for _ in range(3):
        # Console input is not a STOP.
        h.link.write(b'text')
        h.silent(0.2, 'text')
        h.send(STOP)
        pc = h.stopped(INTERRUPT, a=0)
        equal(h.read(pc - 4, 4), struct.pack('<I', brk(14, 0x30b)), 'the break before PC')
        equal(h.regs()[PC], pc, 'PC')
        frames = count()
        check(frames > last, 'frames went from %d to %d' % (last, frames))
        last = frames
        h.ping()
        if _ < 2:
            h.cont()
    h.write(sym['g_leave'], b'\1\0\0\0')
    h.cont()
    equal(h.serve(), 0, 'exit code')


def read_vram(h, x, y, w, height):
    h.send(READ_VRAM, [x, y, w, height])
    data = b''
    while len(data) < w * height * 2:
        words = h.expect(DATA, 'READ_VRAM')
        n = rd32(words, 0)
        equal(n, min(8192, w * height * 2 - len(data)), 'the size of a DATA frame')
        equal(len(words), 2 + n // 2, 'DATA LEN')
        data += struct.pack('<%dH' % (n // 2), *words[2:])
    return struct.unpack('<%dH' % (w * height), data)


def get_display(h):
    h.send(GET_DISPLAY)
    words = h.expect(DATA, 'GET_DISPLAY')
    equal((len(words), rd32(words, 0)), (8, 12), 'LEN and size')
    return words[2:6], rd32(words, 6)


@case('dmsvt:vram')
def vram(h, sym):
    """The host stops the program and reads its VRAM and the frame on display"""
    start = time.monotonic()
    while 'monitor-test\n' not in h.text():
        check(time.monotonic() - start < 60, 'the program did not start')
        h.silent(0.5, 'a program that runs')
    shown = set()
    for tries in range(60):
        h.send(STOP)
        h.stopped(INTERRUPT, a=0)
        equal(h.ping()[1], CAP_STOP | CAP_VRAM, 'capabilities')
        (x, y, w, height), stat = get_display(h)
        equal((x, w, height), (0, 320, 240), 'the display')
        check(y in (0, 256), 'the display is at y %d' % y)
        equal(stat >> 16 & 0x27, 2, 'the mode in GPUSTAT, 320 by 240 and 15 bits')
        frames = struct.unpack('<I', h.read(sym['g_frames'], 4))[0]
        color = lambda n: n & 0x1f | (n >> 5 & 0x1f) << 5 | 0x10 << 10
        equal(set(read_vram(h, x, y, w, height)), {color(frames - 1)}, 'the frame on display')
        shown.add(y)
        h.cont()
        h.silent(0.13, 'a program that runs')
        if (tries >= 3) and (len(shown) == 2):
            break
    equal(len(shown), 2, 'buffers seen')
    h.send(STOP)
    h.stopped(INTERRUPT, a=0)
    pixel = lambda x, y: (y * 64 + x) * 13 & 0xffff
    for x, y, w, height in ((0, 0, 64, 80), (3, 1, 1, 1), (5, 7, 3, 5), (10, 2, 2, 1), (63, 79, 1, 1), (0, 5, 63, 73)):
        equal(read_vram(h, 512 + x, y, w, height), tuple(pixel(x + i, y + j) for j in range(height) for i in range(w)),
              'the pixels at %d,%d, %dx%d' % (x, y, w, height))
    equal(len(read_vram(h, 1020, 510, 8, 4)), 32, 'around the corner')
    equal(read_vram(h, 1023, 0, 514, 1)[513], pixel(0, 0), 'around the right edge')
    for args in ((1024, 0, 1, 1), (0, 512, 1, 1), (0, 0, 0, 1), (0, 0, 1, 0), (0, 0, 1025, 1), (0, 0, 1, 513),
                 (0xffff, 0, 1, 1), (0, 0, 0xffff, 1)):
        h.error(EBADADDR, READ_VRAM, args, 'READ_VRAM %r' % (args,))
    h.error(EBADLEN, READ_VRAM, (0, 0, 1))
    h.error(EBADCMD, 0x10)
    h.write(sym['g_leave'], b'\1\0\0\0')
    h.cont()
    equal(h.serve(), 0, 'exit code')


@case('dmsvt:own')
def own_host(h, sym):
    """The program as its own host, which is how the capture runs on a console"""
    equal(h.serve(), 0, 'exit code')
    check('WRONG' not in h.text(), h.text())
    equal(h.text().count('ok: '), 6, 'checks')


@case('dmcvt:kill')
def vram_after_crash(h, sym):
    """The VRAM can still be read after a crash"""
    crash(h, 9)
    get_display(h)
    equal(len(read_vram(h, 0, 0, 1024, 32)), 32768, 'pixels')


@case('dmcvht:break')
def vram_of_the_crash_screen(h, sym):
    """With installCrashHandler, the crash screen is the picture on display"""
    crash(h, 9)
    region, stat = get_display(h)
    equal(region, [0, 2, 640, 478], 'the display')
    equal(stat >> 16 & 0x6f, 0x4e, 'the mode in GPUSTAT, 640 by 480 and 15 bits')
    equal(set(read_vram(h, 0, 16, 320, 16)), {0, 0x7fff}, 'the colors of the first line of text')


@case('dmcvt:half')
def vram_after_half_a_command(h, sym):
    """After a crash in the middle of a GPU command, the VRAM can't be read, and the monitor goes on"""
    crash(h, 9)
    h.send(READ_VRAM, (0, 0, 1, 1))
    equal(h.expect(ERROR, 'READ_VRAM', 20), [EBADSTATE], 'error code')
    h.ping()


@case('dmvt:upload')
def vram_during_an_upload(h, sym):
    """READ_VRAM waits for an upload that is under way"""
    epc = h.next_break()[2]
    pixels = read_vram(h, 512, 0, 256, 256)
    equal(pixels, tuple(i * 13 & 0xffff for i in range(65536)), 'the pixels')
    h.set_reg(V0, 0)
    h.cont(epc + 4)
    equal(h.serve(), 0, 'exit code')


@case('dmt:files')
def unread_stop(h, sym):
    """A STOP nobody reads, without registerStop, does not get in the way of a PCDRV call"""
    # The receive FIFO of a console keeps 8 bytes of the 11.
    h.link.write(frame(STOP)[:8])
    equal(h.serve(), 0, 'exit code')


def pcdrv_calls(h, count, during=None):
    """Serve calls that all are PCinit, until a STOPPED INTERRUPT or count of them."""
    for n in range(count):
        words = h.expect(STOPPED, 'STOPPED', 60)
        if words[0] == INTERRUPT:
            return n
        equal((words[0], rd32(words, 3)), (BREAKPOINT, brk(0, 0x101)), 'reason and instruction')
        if during:
            during()
        h.result('init', 0, rd32(words, 1))
        during = None
    return count


@case('dmst:pcdrv')
def stop_while_halted(h, sym):
    """A STOP that crosses a PCDRV stop is kept for the next frame, and comes once"""
    for _ in range(3):
        equal(pcdrv_calls(h, 5, lambda: h.send(STOP)), 1, 'calls until the STOPPED INTERRUPT')
        h.cont()
        equal(pcdrv_calls(h, 5), 5, 'calls without another one')
    equal(pcdrv_calls(h, 5, lambda: h.send(STOP)), 1, 'calls until the STOPPED INTERRUPT')
    h.send(STOP)  # It crossed the STOPPED it asked for.
    h.cont()
    equal(pcdrv_calls(h, 5), 5, 'calls without another one')


@case('dimst:pcdrv')
def stop_in_stopped(h, sym):
    """What a FIFO keeps of a STOP that arrives during a STOPPED does not garble the next command"""
    equal(pcdrv_calls(h, 5, lambda: h.regs()), 1, 'calls until the STOPPED INTERRUPT')


@case('dbmst:go')
def endless_data(h, sym):
    """A link that always has data slows the program down, and does not stop it"""
    equal(h.serve(), 0, 'exit code')
    equal(h.calls, ['init'], 'calls')


@case('dwmt:wedged')
def wedged(h, sym):
    """Text on a link that takes no data"""
    code = h.serve()
    check('WRONG' not in h.text(), h.text())
    equal(code, 0, 'exit code')
    check('lost' not in h.text(), 'text that was given up came out')


@case('dmt:new')
def new_code(h, sym):
    """WRITE_MEM over cached code: the program runs the new one"""
    epc = h.next_break()[2]
    h.write(sym['g_code'], struct.pack('<4I', 0x03e00008, 0x24020002, 0, 0) * 256)
    h.result('init', 0, epc)
    code = h.serve()
    check('WRONG' not in h.text(), h.text())
    equal(code, 0, 'exit code')


@case('dmct:kill')
def failed_assert(h, sym):
    """A failed assert: its text, then a crash report"""
    crash(h, 9)
    check(': a failed assert\n' in h.text(), repr(h.text()))


@case('dmst:kill')
def failed_assert_alone(h, sym):
    """Without registerCrashReport, the text alone"""
    h.silent(4, 'an abort nobody reports')
    check(': a failed assert\n' in h.text(), repr(h.text()))


@case('4dmct:exit')
def category_taken(h, sym):
    """A program with a break handler for category 4: install's message gets to the host"""
    crash(h, 9)
    check('category already has a handler\n' in h.text(), repr(h.text()))


def no_driver(h, sym):
    text = h.emulator_log('no host link driver')
    check('no host link driver installed' in text, text[-500:])
    check('monitor-test\n' not in text, 'the program ran')


@case('mt:exit')
def install_without_driver(h, sym):
    """install without a driver aborts, with a message"""
    no_driver(h, sym)


@case('tc:exit')
def report_without_driver(h, sym):
    """So does registerCrashReport"""
    no_driver(h, sym)


@case('st:exit')
def stop_without_driver(h, sym):
    """And registerStop"""
    no_driver(h, sym)


def cost(h):
    equal(h.serve(), 0, 'exit code')
    return next(l for l in h.text().split('\n') if l.startswith('frame callbacks'))


@case('dmt:cost')
def cost_without_stop(h, sym):
    """What the frame callbacks take without registerStop"""
    return cost(h)


@case('dmst:cost')
def cost_with_stop(h, sym):
    """What they take with it, when nothing was received"""
    return cost(h)


# Under psxmon: what it does with the program, started by the resident monitor.
PSXMON_CASES = [
    # configuration, exit status, text wanted from psxmon and the program
    ('dmcst:files', 0, ['psxmon: exit code 0', 'monitor-test: 0 failed']),
    ('dmcst:text', 0, ['printf -12 abc\nwrite with a zero\nputs']),
    ('dmcst:exit', 42, ['psxmon: exit code 42']),
    ('dmcst:break', 126, ['ExcCode 9', 's0 ']),
    ('dmcst:interrupt', 126, ['PCDRV call from an interrupt handler']),
    ('dmcst:kill', 126, [': a failed assert', 'ExcCode 9']),
    ('dmcst:address', 126, ['AdEL', 's1 11110011']),
    # Without the takeover, the resident monitor serves the program.
    ('dhmcs:files', 0, ['psxmon: exit code 0', 'monitor-test: 0 failed']),
]


def run_case(args, f, config, sym, home):
    with Emulator(args, home, configure(config, os.path.join(home, 'monitor-test.ps-exe'))) as emulator:
        link = Link('127.0.0.1:%d' % emulator.port)
        log = os.path.join(home, 'log')
        try:
            return f(Host(link, args, log), sym)
        except (OSError, SystemExit) as e:
            # The link breaks when the emulator dies.
            time.sleep(1)
            with open(log, 'rb') as output:
                tail = output.read().decode('latin-1')[-2000:]
            raise Failure('%s, emulator exit status %s, its last output:\n%s' % (e, emulator.process.poll(), tail)) from e
        finally:
            link.sock.close()


def run_psxmon(args, config, status, wanted, home):
    exe = configure(config, os.path.join(home, 'monitor-test.ps-exe'))
    files = os.path.join(home, 'files')
    os.mkdir(files)
    with Emulator(args, home, args.resident) as emulator:
        Link('127.0.0.1:%d' % emulator.port).sock.close()  # it is up
        done = subprocess.run([args.psxmon, 'run', exe, '--port', 'tcp:127.0.0.1:%d' % emulator.port, '--pcdrv',
                               files, '--timeout', '60'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    text = done.stdout.decode('latin-1')
    equal(done.returncode, status, text + '\nexit status')
    for want in wanted:
        check(want in text, 'no %r in:\n%s' % (want, text))
    if config.endswith(':files'):
        with open(os.path.join(files, 'monitor-test.bin'), 'rb') as f:
            equal(f.read(), PATTERN, 'the file')


def png_size(path):
    check(os.path.exists(path), 'no ' + os.path.basename(path))
    with open(path, 'rb') as f:
        head = f.read(24)
    equal(head[:8], b'\x89PNG\r\n\x1a\n', 'the start of ' + path)
    return struct.unpack('>2I', head[16:24])


def run_screenshot(args, home):
    def psxmon(emulator, status, *command):
        done = subprocess.run([os.path.abspath(args.psxmon), *command, '--port', 'tcp:127.0.0.1:%d' % emulator.port],
                              cwd=home, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        equal(done.returncode, status, done.stdout.decode('latin-1') + '\nexit status')

    # The status is 124 as the program still runs at the end of the time.
    exe = configure('dmsvt:vram', os.path.join(home, 'vram.ps-exe'))
    with Emulator(args, home, args.resident) as emulator:
        Link('127.0.0.1:%d' % emulator.port).sock.close()
        psxmon(emulator, 124, 'run', exe, '--screenshot', 'run.png', '--screenshot-at', '3', '--timeout', '6')
        psxmon(emulator, 0, 'screenshot')
        psxmon(emulator, 0, 'screenshot', '--vram', '-o', 'vram.png')
        psxmon(emulator, 0, 'screenshot', '-o', 'again.png')
    # This one is busy when the STOP comes, and answers it 5 seconds later.
    exe = configure('dmsvt:late', os.path.join(home, 'late.ps-exe'))
    with Emulator(args, home, args.resident) as emulator:
        Link('127.0.0.1:%d' % emulator.port).sock.close()
        psxmon(emulator, 124, 'run', exe, '--screenshot', 'late.png', '--screenshot-at', '2', '--timeout', '14')
    # The time is up as soon as the STOP is out, and the program still has to go on.
    exe = configure('dmsvt:vram', os.path.join(home, 'end.ps-exe'))
    with Emulator(args, home, args.resident) as emulator:
        Link('127.0.0.1:%d' % emulator.port).sock.close()
        psxmon(emulator, 124, 'run', exe, '--screenshot', 'end.png', '--screenshot-at', '3', '--timeout', '3.001')
    for name in ('run', 'screenshot', 'again', 'late', 'end'):
        equal(png_size(os.path.join(home, name + '.png')), (320, 240), name + '.png')
    equal(png_size(os.path.join(home, 'vram.png')), (1024, 512), 'vram.png')


def main():
    if len(sys.argv) == 4 and sys.argv[1] == '--configure':
        configure(*sys.argv[2:])
        return
    p = argparse.ArgumentParser(description='Test the monitor inside a psyqo program.')
    p.add_argument('--cpu', default='-interpreter', choices=['-interpreter', '-dynarec'])
    p.add_argument('--jobs', type=int, default=3, help='cases to run at a time')
    p.add_argument('--timeout', type=float, default=5, help='seconds to wait for an answer')
    p.add_argument('--psxmon', help='test with this psxmon as the host')
    p.add_argument('--resident', metavar='PS-EXE', help='monitor-retail.ps-exe, which --psxmon needs')
    p.add_argument('emulator')
    p.add_argument('bios')
    p.add_argument('case', nargs='*', help='only these')
    args = p.parse_args()
    if args.psxmon and not args.resident:
        p.error('--psxmon needs --resident')
    if not os.environ.get('DISPLAY'):
        os.execvp('xvfb-run', ['xvfb-run', '-a', sys.executable, *sys.argv])

    # A kill from outside has to take the emulator along.
    signal.signal(signal.SIGTERM, signal.default_int_handler)

    sym = symbols()
    dynarec = args.cpu == '-dynarec'
    todo = []
    if args.psxmon:
        for config, status, wanted in PSXMON_CASES:
            todo.append(('psxmon', config, config.endswith(':address'),
                         lambda home, c=config, s=status, w=wanted: run_psxmon(args, c, s, w, home)))
        todo.append(('psxmon', 'screenshots of the running program', False, lambda home: run_screenshot(args, home)))
    else:
        for f, config, interpreter in CASES:
            todo.append((f.__name__, f.__doc__, interpreter,
                         lambda home, f=f, c=config: run_case(args, f, c, sym, home)))
    def verdict(name, what, run):
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as home:
            try:
                note = run(home)
                return True, 'PASS %s: %s%s' % (name, what, '\n     ' + note if note else '')
            except (Failure, SystemExit) as e:
                return False, 'FAIL %s: %s\n     %s' % (name, what, e)

    # The dynarec raises no address errors on loads.
    todo = [(name, what, run) for name, what, interpreter, run in todo
            if (not args.case or name in args.case) and not (interpreter and dynarec)]
    failed = passed = 0
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        try:
            for good, text in pool.map(lambda t: verdict(*t), todo):
                print(text, flush=True)
                passed += good
                failed += not good
        except KeyboardInterrupt:
            pool.shutdown(wait=False, cancel_futures=True)
            for emulator in list(Emulator.running):
                emulator.kill()
            raise
    print('psyqo monitor: %d passed, %d failed' % (passed, failed))
    sys.exit(1 if failed or not passed else 0)


if __name__ == '__main__':
    main()
