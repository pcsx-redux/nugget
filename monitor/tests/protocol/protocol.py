#!/usr/bin/env python3
# Host-side test suite for the monitor's byte links, against monitor/PROTOCOL.md:
#   protocol.py [options] <serial port | host:port> [test...]
# The monitor has to be running already. A serial port is opened at 115200, the
# monitor's initial rate; host:port is PCSX-Redux's SIO1 server in raw mode,
# which run.sh sets up. See README.md.
import argparse
import os
import select
import socket
import struct
import sys
import time

# Values from PROTOCOL.md, sections 3, 4, 7 and 10.
PING, READ_MEM, WRITE_MEM, GET_REGS, SET_REG, SET_BP, CLR_BP, LOAD, RUN, CONT, STOP, STEP, SET_BAUD = range(1, 14)
LZ4 = 0x8000
ACK, DATA, REGS, PONG, ERROR, HELLO, STOPPED = 0x40, 0x41, 0x42, 0x43, 0x4F, 0x80, 0x81
EBADCMD, EBADSTATE, EBADADDR, EBADREG, EBADLEN, ECKSUM, ENOFD, EDECODE = range(1, 9)
CAP_LZ4, CAP_STOP, CAP_SLOT = 1, 2, 4
MAX_LEN = 4112
BREAKPOINT, INTERRUPT, DATA_WATCH, FAULT = 1, 2, 3, 4
SR, LO, HI, BADVADDR, CAUSE, PC = range(32, 38)
EXEC, READ, WRITE, READWRITE = range(4)
EXACT = 0xffffffff

CODE = 0x80010000
VAR = 0x80020000
STACK = 0x801ff000


class Failure(Exception):
    pass


class Skip(Exception):
    pass


def check(cond, what):
    if not cond:
        raise Failure(what)


def equal(got, want, what):
    if got != want:
        show = lambda v: hex(v) if isinstance(v, int) else repr(v)
        raise Failure('%s: got %s, want %s' % (what, show(got), show(want)))


# ---- link and frames ----

class Link:
    def __init__(self, port):
        self.sock = None
        if ':' in port and not port.startswith('/'):
            host, tcp = port.rsplit(':', 1)
            limit = time.monotonic() + 60  # the emulator may still be starting
            while self.sock is None:
                try:
                    self.sock = socket.create_connection((host, int(tcp)))
                except ConnectionRefusedError:
                    if time.monotonic() > limit:
                        raise
                    time.sleep(0.2)
            self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            self.fd = self.sock.fileno()
        else:
            import termios
            import tty
            self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
            tty.setraw(self.fd)
            attr = termios.tcgetattr(self.fd)
            attr[2] = (attr[2] | termios.CLOCAL | termios.CREAD) & ~(termios.CSTOPB | termios.CRTSCTS)
            attr[4] = attr[5] = termios.B115200
            termios.tcsetattr(self.fd, termios.TCSANOW, attr)
            termios.tcflush(self.fd, termios.TCIOFLUSH)
        self.buf = b''

    def write(self, data):
        while data:
            data = data[os.write(self.fd, data):]

    def byte(self, deadline):
        if not self.buf:
            left = deadline - time.monotonic()
            if left <= 0 or not select.select([self.fd], [], [], left)[0]:
                return None
            self.buf = os.read(self.fd, 65536)
            if not self.buf:
                raise SystemExit('the link closed')
        b = self.buf[0]
        self.buf = self.buf[1:]
        return b


def fletcher(words):
    s1 = s2 = 0
    for w in words:
        s1 = (s1 + w) & 0xffffffff
        s2 = (s2 + s1) & 0xffffffff
    return ((s2 % 65535) << 16 | (s1 % 65535)) or 0xffffffff


def u32(*values):
    return [h for v in values for h in (v & 0xffff, v >> 16)]


def pack(data):
    data += b'\0' * (len(data) & 1)
    return list(struct.unpack('<%dH' % (len(data) // 2), data))


def frame(type, payload=(), ck=None):
    words = [type, len(payload), *payload]
    if ck is None:
        ck = fletcher(words)
    return struct.pack('<BH%dHI' % len(words), 0, 0x55aa, *words, ck)


def rd32(words, i):
    return words[i] | words[i + 1] << 16


class Monitor:
    def __init__(self, link, args):
        self.link = link
        self.args = args
        self.caps = 0
        self.console = bytearray()

    def send(self, type, payload=(), ck=None):
        self.link.write(frame(type, payload, ck))

    def recv(self, timeout=None):
        """The next frame as (type, words), or None. Console text is kept apart."""
        deadline = time.monotonic() + (timeout or self.args.timeout)
        byte = lambda: self.link.byte(deadline)
        while True:
            b = byte()
            if b is None:
                return None
            if b:
                self.console.append(b)
                continue
            head = [byte() for _ in range(6)]
            if None in head:
                raise Failure('a frame stopped after its start byte')
            sync, type, count = struct.unpack('<3H', bytes(head))
            equal(sync, 0x55aa, 'SYNC')
            check(count <= MAX_LEN, 'a frame of %d words' % count)
            deadline += count * 2 / 5000
            body = [byte() for _ in range(count * 2 + 4)]
            if None in body:
                raise Failure('a frame of type %#x stopped before its end' % type)
            words = list(struct.unpack('<%dH' % count, bytes(body[:-4])))
            equal(struct.unpack('<I', bytes(body[-4:]))[0], fletcher([type, count, *words]),
                  'checksum of a frame of type %#x' % type)
            return type, words

    def expect(self, want, what, timeout=None):
        got = self.recv(timeout)
        check(got is not None, '%s: no answer, want type %#x' % (what, want))
        if got[0] != want:
            raise Failure('%s: got type %#x %s, want type %#x' % (what, got[0], ['%04x' % w for w in got[1][:8]], want))
        return got[1]

    def silent(self, seconds, what):
        got = self.recv(seconds)
        if got is not None:
            raise Failure('%s: got type %#x %s, want no frame' % (what, got[0], ['%04x' % w for w in got[1][:8]]))

    def ack(self, type, payload=(), what=None, ck=None):
        self.send(type, payload, ck)
        equal(self.expect(ACK, what or 'command %#x' % type), [], 'ACK payload')

    def error(self, code, type, payload=(), what=None, ck=None):
        self.send(type, payload, ck)
        self.expect_error(code, what or 'command %#x' % type)

    def expect_error(self, code, what):
        equal(self.expect(ERROR, what), [code], '%s: error code' % what)

    def ping(self, payload=()):
        self.send(PING, payload)
        words = self.expect(PONG, 'PING')
        equal(len(words), 4, 'PONG LEN')
        equal(words[0], 2, 'proto_ver')
        self.caps = words[1]
        return words

    def read(self, addr, count):
        self.send(READ_MEM, u32(addr, count))
        data = b''
        while True:
            words = self.expect(DATA, 'READ_MEM')
            n = rd32(words, 0)
            check(n <= 8192, 'a DATA frame of %d bytes' % n)
            equal(len(words), 2 + (n + 1) // 2, 'DATA LEN')
            data += struct.pack('<%dH' % (len(words) - 2), *words[2:])[:n]
            if len(data) >= count:
                equal(len(data), count, 'bytes read')
                return data

    def write(self, addr, data, type=WRITE_MEM):
        for off in range(0, len(data), 8192):
            part = data[off:off + 8192]
            self.ack(type, u32(addr + off, len(part)) + pack(part), 'WRITE_MEM')

    def regs(self):
        self.send(GET_REGS)
        words = self.expect(REGS, 'GET_REGS')
        equal(len(words), 76, 'REGS LEN')
        return [rd32(words, i * 2) for i in range(38)]

    def set_reg(self, idx, value):
        self.ack(SET_REG, [idx] + u32(value), 'SET_REG')

    def set_bp(self, kind, addr, mask=EXACT):
        self.ack(SET_BP, [kind] + u32(addr, mask), 'SET_BP')

    def run(self, code, pc=CODE):
        """Load a program (a list of instructions) at CODE and start it."""
        self.write(CODE, struct.pack('<%dI' % len(code), *code), LOAD)
        self.start(pc)

    def start(self, pc=CODE, gp=0, sp=STACK):
        self.ack(RUN, u32(pc, gp, sp), 'RUN')

    def cont(self, pc=None):
        if pc is not None:
            self.set_reg(PC, pc)
        self.ack(CONT, (), 'CONT')

    def stopped(self, reason, epc=None, a=None, b=0, what='STOPPED'):
        words = self.expect(STOPPED, what)
        equal(len(words), 7, 'STOPPED LEN')
        got = (words[0], rd32(words, 1), rd32(words, 3), rd32(words, 5))
        what += ' (%d, epc %#x, a %#x, b %#x)' % got
        if reason == DATA_WATCH and self.args.emulator:
            # PCSX-Redux leaves the status bits of DCIC at 0, so the monitor
            # cannot tell a watch from an exec breakpoint there.
            equal(got[0], BREAKPOINT, what + ': reason, in the emulator')
        else:
            equal(got[0], reason, what + ': reason')
            if a is not None:
                equal(got[2], a, what + ': a')
        if epc is not None:
            equal(got[1], epc, what + ': epc')
        equal(got[3], b, what + ': b')
        return got[1]

    def fresh(self):
        """HALTED with no halted context, no breakpoint and no IRQ enabled."""
        self.ack(CLR_BP, [EXEC])
        self.ack(CLR_BP, [READ])
        self.run([*VBLANK_OFF, brk(4, 1)])
        self.expect(HELLO, 'break 4, 1')

    def recover(self, tries=3):
        """After a failed test: finish any frame, stop a target, and PING."""
        for _ in range(tries):
            self.link.write(b'\0' * 8232)
            self.send(PING)
            limit = time.monotonic() + 3
            while time.monotonic() < limit:
                try:
                    got = self.recv(1)
                except Failure:
                    continue
                if got is None:
                    self.send(PING)
                elif got[0] == PONG:
                    while self.recv(0.5) is not None:
                        pass
                    return True
        return False


# ---- the few instructions the targets are made of ----

NOP = 0
ZERO, V0, V1, A0, T0, T1, T2 = 0, 2, 3, 4, 8, 9, 10


def brk(code1, code2=0):
    return code1 << 16 | code2 << 6 | 0x0d


def lui(rt, imm):
    return 0x3c000000 | rt << 16 | imm


def ori(rt, rs, imm):
    return 0x34000000 | rs << 21 | rt << 16 | imm


def addiu(rt, rs, imm):
    return 0x24000000 | rs << 21 | rt << 16 | imm & 0xffff


def lw(rt, off, base):
    return 0x8c000000 | base << 21 | rt << 16 | off & 0xffff


def sw(rt, off, base):
    return 0xac000000 | base << 21 | rt << 16 | off & 0xffff


def bne(rs, rt, delta):
    return 0x14000000 | rs << 21 | rt << 16 | delta & 0xffff


def jr(rs):
    return rs << 21 | 8


def mfc0(rt, rd):
    return 0x40000000 | rt << 16 | rd << 11


def mtc0(rt, rd):
    return 0x40800000 | rt << 16 | rd << 11


BRK = brk(7, 0)
EXIT = brk(4, 0)
VBLANK_ON = [
    lui(T0, 0x1f80),
    addiu(T1, ZERO, -2),
    sw(T1, 0x1070, T0),  # I_STAT: acknowledge VBlank
    addiu(T1, ZERO, 1),
    sw(T1, 0x1074, T0),  # I_MASK: VBlank only
    NOP,
]
VBLANK_OFF = [lui(T0, 0x1f80), sw(ZERO, 0x1074, T0), NOP]
SPIN = [addiu(T2, T2, 1), bne(T0, ZERO, -2), NOP]


def busy(loops):
    """Around 5 * loops << 16 cycles."""
    return [lui(T2, loops), addiu(T2, T2, -1), bne(T2, ZERO, -2), NOP]


# ---- tests ----

TESTS = []


def test(f):
    TESTS.append(f)
    return f


@test
def ping(m):
    """PING, with and without a payload"""
    first = m.ping()
    equal(m.ping([1]), first, 'PONG to a PING with a payload')
    equal(m.ping([0] * 16), first, 'PONG to the longest PING')


@test
def no_context(m):
    """No halted context: SET_REG and CONT answer EBADSTATE, GET_REGS zeros"""
    m.fresh()
    m.error(EBADSTATE, CONT)
    m.error(EBADSTATE, SET_REG, [V0, 0, 0])
    regs = m.regs()
    regs[BADVADDR] = 0
    equal(regs, [0] * 38, 'REGS')
    m.ping()


@test
def unknown_command(m):
    """Unknown TYPE: EBADCMD, whatever the payload"""
    for type in (0x00, STEP, 0x0e, 0x1f, 0x20, ACK, HELLO, 0x100 | PING, 0x7fff):
        m.error(EBADCMD, type, what='TYPE %#x' % type)
    for type in (PING, READ_MEM, GET_REGS, CONT, STOP):
        m.error(EBADCMD, type | LZ4, what='MON_LZ4 on TYPE %#x' % type)
    m.error(EBADCMD, STEP, [1, 2, 3])
    m.error(EBADCMD, SET_BP, [4] + u32(VAR, EXACT), 'SET_BP kind 4')
    m.ping()


@test
def bad_checksum(m):
    """A wrong or a zero checksum: ECKSUM, before anything else is looked at"""
    good = fletcher([PING, 0])
    m.error(ECKSUM, PING, ck=good ^ 1, what='low word wrong')
    m.error(ECKSUM, PING, ck=good ^ 0x10000, what='high word wrong')
    m.error(ECKSUM, PING, ck=0, what='checksum 0')
    m.error(ECKSUM, STEP, ck=0, what='unknown TYPE, checksum 0')
    m.error(ECKSUM, PING, [0] * 17, ck=0, what='over 16 words, checksum 0')
    m.write(VAR, b'\x11' * 8)
    # The bytes are stored as they arrive: ECKSUM says so too late for them.
    for type in (WRITE_MEM, LOAD):
        m.error(ECKSUM, type, u32(VAR, 4) + pack(b'abcd'), ck=0)
    equal(m.read(VAR, 8), b'abcd' + b'\x11' * 4, 'memory after ECKSUM')
    m.ping()


@test
def bad_length(m):
    """Commands over 16 words and bulk frames under 4: EBADLEN"""
    for count in (17, 100, MAX_LEN):
        m.error(EBADLEN, PING, [0] * count, 'PING of %d words' % count)
    m.error(EBADLEN, STEP, [0] * 17, 'unknown TYPE of 17 words')
    for type in (WRITE_MEM, LOAD):
        for count in range(4):
            m.error(EBADLEN, type, [0] * count, 'bulk frame of %d words' % count)
        m.error(EBADLEN, type, [0] * 3, 'short bulk frame, checksum 0', ck=0)
    m.error(EBADLEN, SET_BAUD, [0])
    m.ping()


@test
def overlong_frame(m):
    """A LEN no frame can have is noise: no answer, and the next frame is read"""
    for count in (MAX_LEN + 1, 0x8000, 0xffff):
        m.link.write(struct.pack('<B3H', 0, 0x55aa, PING, count))
        m.silent(0.3, 'LEN %d' % count)
        m.ping()
        m.link.write(struct.pack('<B3H', 0, 0x55aa, WRITE_MEM, count))
        m.ping()
    # The longest frame there is.
    data = bytes(i * 7 & 0xff for i in range((MAX_LEN - 4) * 2))
    m.ack(WRITE_MEM, u32(VAR, len(data)) + pack(data), 'WRITE_MEM of %d words' % MAX_LEN)
    equal(m.read(VAR, len(data)), data, 'memory')


@test
def framing(m):
    """Console bytes, runs of zeros and broken SYNCs around a frame"""
    ping = frame(PING)
    for noise in (b'console text\n', b'\0' * 50, b'\0\xaa', b'\0\xaa\xaa', b'\0\x55\xaa', b'\0x\0', b'\xaa\x55\x01'):
        m.link.write(noise + ping)
        equal(len(m.expect(PONG, 'PING after %r' % noise)), 4, 'PONG LEN')
    m.silent(0.3, 'after the PONGs')


@test
def resync(m):
    """A frame that lost its end is finished by 8232 zeros: ECKSUM, then PONG"""
    for type, count in ((PING, 3), (PING, MAX_LEN), (WRITE_MEM, 100)):
        payload = u32(VAR, (count - 4) * 2)[:count] if type == WRITE_MEM else [1]
        m.link.write(struct.pack('<B3H%dH' % len(payload), 0, 0x55aa, type, count, *payload) + b'\0' * 8232)
        m.expect_error(ECKSUM, 'the frame the zeros finished')
        m.ping()


@test
def memory(m):
    """READ_MEM and WRITE_MEM lengths and alignments"""
    equal(m.read(VAR, 0), b'', 'READ_MEM of nothing')
    data = bytes((i * i >> 3) & 0xff for i in range(20001))
    m.write(VAR + 1, data)
    equal(m.read(VAR + 1, len(data)), data, 'memory')
    m.write(VAR, b'\x22' * 12)
    m.ack(WRITE_MEM, u32(VAR, 3) + pack(b'abcdefgh'), 'payload past len')
    m.ack(WRITE_MEM, u32(VAR + 8, 100) + pack(b'yz'), 'payload short of len')
    equal(m.read(VAR, 12), b'abc' + b'\x22' * 5 + b'yz' + b'\x22' * 2, 'memory')
    m.ack(WRITE_MEM, u32(VAR, 0), 'WRITE_MEM of nothing')


@test
def lz4(m):
    """MON_LZ4: EBADLEN, EBADSTATE, ECKSUM, EDECODE, and a stream in slices"""
    raw = b'monitor lz4'
    block = bytes([len(raw) << 4]) + raw

    def part(off, data, rawlen=len(raw), clen=len(block), nbytes=None):
        return u32(VAR, rawlen, clen, off, len(data) if nbytes is None else nbytes) + pack(data)

    for type in (WRITE_MEM | LZ4, LOAD | LZ4):
        if not m.caps & CAP_LZ4:
            m.error(EBADCMD, type, part(0, block))
            m.error(EBADCMD, type, [0] * 3, ck=0)
            continue
        m.write(VAR, b'\0' * 32)
        m.ack(type, part(0, block))
        equal(m.read(VAR, 12), raw + b'\0', 'decoded')
        m.write(VAR, b'\0' * 32)
        m.ack(type, part(0, block[:5]))
        m.ack(type, part(5, block[5:]))
        equal(m.read(VAR, 12), raw + b'\0', 'decoded from two slices')

        m.error(EBADLEN, type, [0] * 9, 'LZ4 frame of 9 words')
        m.error(EBADLEN, type, part(0, block, nbytes=len(block) + 1), 'nbytes past the payload')
        m.error(EBADLEN, type, part(0, block, clen=len(block) - 1), 'nbytes past clen')
        m.error(EBADSTATE, type, part(4, block[4:]), 'a slice with no stream')
        m.ack(type, part(0, block[:4]))
        m.error(EBADSTATE, type, part(6, block[6:]), 'a slice after a gap')
        m.error(EBADSTATE, type, part(4, block[4:]), 'a slice of the stream the error dropped')
        m.error(EDECODE, type, part(0, block, rawlen=len(raw) + 1), 'rawlen too long')
        m.error(EDECODE, type, part(0, block, rawlen=len(raw) - 1), 'rawlen too short')
        m.error(ECKSUM, type, part(0, block), ck=0)
        m.error(ECKSUM, type, part(0, block, rawlen=1), 'wrong rawlen, checksum 0', ck=0)
        m.error(ECKSUM, type, [0] * 9, 'LZ4 frame of 9 words, checksum 0', ck=0)
    m.ping()


@test
def registers(m):
    """GET_REGS, SET_REG and EBADREG on a stopped program"""
    m.run([ori(V0, ZERO, 0x1234), BRK, sw(V0, 0, A0), EXIT])
    m.stopped(BREAKPOINT, CODE + 4, BRK)
    regs = m.regs()
    equal(regs[V0], 0x1234, 'v0')
    equal(regs[29], STACK, 'sp')
    equal(regs[PC], CODE + 4, 'PC')
    for idx in (38, 0x100, 0xffff):
        m.error(EBADREG, SET_REG, [idx, 0, 0])
    m.set_reg(ZERO, 0xffffffff)
    m.set_reg(V0, 0xcafe0001)
    m.set_reg(A0, VAR)
    regs[V0], regs[A0] = 0xcafe0001, VAR
    equal(m.regs(), regs, 'REGS after SET_REG')
    m.cont(CODE + 8)
    m.stopped(BREAKPOINT, CODE + 12, EXIT)
    equal(m.read(VAR, 4), struct.pack('<I', 0xcafe0001), 'what the program stored')


@test
def fault(m):
    """An address error stops with its ExcCode and BadVaddr"""
    m.run([lui(A0, 0x8002), lw(V0, 1, A0), NOP, EXIT])
    m.stopped(FAULT, CODE + 4, 4, VAR + 1)
    equal(m.regs()[BADVADDR], VAR + 1, 'BadVaddr')
    m.cont(CODE + 8)
    m.stopped(BREAKPOINT, CODE + 12, EXIT)


@test
def stop(m):
    """STOP: nothing while HALTED, STOPPED INTERRUPT while RUNNING"""
    m.send(STOP)
    m.silent(0.3, 'STOP while HALTED')
    m.ping()
    if not m.caps & CAP_STOP:
        raise Skip('no MON_CAP_STOP')
    m.run(VBLANK_ON + SPIN)
    m.silent(0.3, 'a program that spins')
    for _ in range(3):
        m.send(STOP)
        pc = m.stopped(INTERRUPT, a=0)
        check(CODE <= pc < CODE + 0x24, 'stopped at %#x, outside the program' % pc)
        m.cont()
    m.send(STOP)
    m.stopped(INTERRUPT, a=0)


@test
def stop_crossing(m):
    """A STOP that crosses another stop leaves the next command alone"""
    if not m.caps & CAP_STOP:
        raise Skip('no MON_CAP_STOP')
    m.fresh()
    code = VBLANK_OFF + busy(0x40) + [BRK]
    end = CODE + 4 * (len(code) - 1)
    m.run(code)
    wire = frame(STOP)
    failed = []
    for n in range(len(wire) + 1):
        # n bytes come while the program runs with no interrupt. The SIO1 FIFO
        # keeps 8 of them, the last one in the place of those before it.
        m.link.write(wire[:n] if n <= 8 else wire[:7] + wire[n - 1:n])
        m.stopped(BREAKPOINT, end, BRK, what='%d bytes of a STOP' % n)
        # The rest comes ahead of the next command.
        m.link.write(wire[n:])
        m.send(GET_REGS)
        got = m.recv(1)
        if got is None or got[0] != REGS:
            failed.append('%d: %s' % (n, 'no answer' if got is None else 'type %#x %s' % got))
            check(m.recover(), 'no PONG after a STOP cut at %d' % n)
        m.cont(CODE)
    m.stopped(BREAKPOINT, end, BRK)
    check(not failed, 'GET_REGS after a STOP cut at ' + ', '.join(failed))
    m.ping()


@test
def set_baud(m):
    """SET_BAUD to the rate in use: both windows, and a window nobody answers"""
    if not m.args.reload:
        m.error(EBADCMD, SET_BAUD, [18])
        return
    m.ack(SET_BAUD, [m.args.reload])
    time.sleep(0.05)
    m.send(PING)
    equal(m.expect(PONG, 'PING in window 1'), [2], 'PONG in window 1')
    m.send(PING, [1])
    equal(m.expect(PONG, 'PING in window 2'), [2], 'PONG in window 2')
    m.ping()
    m.ack(SET_BAUD, [m.args.reload])
    m.silent(0.3, 'a window with no PING')
    # Bytes that are no PING are dropped in the window; the first unknown
    # command answered says it is over.
    begin = time.monotonic()
    while True:
        m.send(STEP)
        got = m.recv(1)
        if got is not None:
            break
        check(time.monotonic() - begin < 60, 'the window did not expire')
    equal(got, (ERROR, [EBADCMD]), 'the answer after the window')
    while m.recv(0.5) is not None:
        pass
    m.ping()


# Hardware breakpoints. They belong to the program: while it is stopped, no
# access the monitor makes for the host may set one off.

# break; lw v0, 0(VAR); sw v0, 4(VAR); exit
WATCHED = [BRK, lui(A0, 0x8002), lw(V0, 0, A0), NOP, sw(V0, 4, A0), NOP, EXIT]


def poke_around(m):
    """Every access the host can have the monitor make to VAR."""
    regs = m.regs()
    equal(m.read(VAR, 4), b'\x78\x56\x34\x12', 'READ_MEM of the watched word')
    m.write(VAR, b'\x01\x02\x03\x04' * 2)
    equal(m.read(VAR, 8), b'\x01\x02\x03\x04' * 2, 'the watched word after WRITE_MEM')
    m.silent(0.2, 'after the accesses')
    equal(m.regs(), regs, 'REGS after the accesses')


@test
def bp_exec(m):
    """An exec breakpoint, armed before RUN and again at a stop"""
    m.fresh()
    m.set_bp(EXEC, CODE + 8)
    m.ping()
    m.run([ori(V0, ZERO, 1), ori(V0, V0, 2), ori(V0, V0, 4), ori(V0, V0, 8), EXIT])
    m.stopped(BREAKPOINT, CODE + 8, 0)
    if not m.args.emulator:  # it stops with the instruction already run
        equal(m.regs()[V0], 3, 'v0')
    m.set_bp(EXEC, CODE + 12)
    m.cont()
    m.stopped(BREAKPOINT, CODE + 12, 0)
    m.cont()
    m.stopped(BREAKPOINT, CODE + 16, EXIT)


def watch(m, kind, epc):
    m.fresh()
    m.write(VAR, b'\x78\x56\x34\x12' * 2)
    m.run(WATCHED)
    m.stopped(BREAKPOINT, CODE, BRK)
    addr = VAR + 4 if kind == WRITE else VAR
    m.set_bp(kind, addr)
    poke_around(m)
    m.cont(CODE + 4)
    m.stopped(DATA_WATCH, epc, addr)
    # The stop disarmed it.
    m.cont()
    m.stopped(BREAKPOINT, CODE + 24, EXIT)


@test
def bp_read(m):
    """A read watch: not set off by READ_MEM, set off by the program"""
    watch(m, READ, CODE + 8)


@test
def bp_write(m):
    """A write watch: not set off by WRITE_MEM, set off by the program"""
    watch(m, WRITE, CODE + 16)


@test
def bp_readwrite(m):
    """A read/write watch"""
    watch(m, READWRITE, CODE + 8)


@test
def bp_wide(m):
    """Breakpoints whose masks cover the monitor itself, while HALTED"""
    m.fresh()
    for kind in (EXEC, READWRITE):
        m.set_bp(kind, 0, 0)
        m.ping()
        equal(m.read(CODE + 12, 4), struct.pack('<I', brk(4, 1)), 'memory')
        m.ack(CLR_BP, [kind])
    m.ping()


@test
def bp_clear(m):
    """CLR_BP takes one kind away and leaves the other"""
    m.fresh()
    m.run(WATCHED)
    m.stopped(BREAKPOINT, CODE, BRK)
    m.set_bp(READ, VAR)
    m.set_bp(EXEC, CODE + 20)
    m.ack(CLR_BP, [READ])
    m.cont(CODE + 4)
    m.stopped(BREAKPOINT, CODE + 20, 0, what='the exec breakpoint alone')
    m.set_bp(WRITE, VAR + 4)
    m.set_bp(EXEC, CODE + 4)
    m.ack(CLR_BP, [EXEC])
    m.cont(CODE + 4)
    m.stopped(DATA_WATCH, CODE + 16, VAR + 4, what='the watch alone')
    m.set_bp(READ, VAR)
    m.ack(CLR_BP, [READ])
    m.cont(CODE + 4)
    m.stopped(BREAKPOINT, CODE + 24, EXIT, what='no breakpoint')


@test
def bp_across_stops(m):
    """An armed watch outlives a software break and a fault, and their service"""
    m.fresh()
    m.write(VAR, b'\x78\x56\x34\x12' * 2)
    m.run([BRK, BRK, lui(A0, 0x8002), lw(V1, 9, A0), NOP, *WATCHED[1:]])
    m.stopped(BREAKPOINT, CODE, BRK)
    m.set_bp(READ, VAR)
    m.cont(CODE + 4)
    m.stopped(BREAKPOINT, CODE + 4, BRK)
    poke_around(m)
    m.cont(CODE + 8)
    m.stopped(FAULT, CODE + 12, 4, VAR + 9)
    m.write(VAR, b'\x78\x56\x34\x12' * 2)
    poke_around(m)
    m.cont(CODE + 16)
    m.stopped(DATA_WATCH, CODE + 24, VAR)


@test
def bp_break_in_watch(m):
    """A software break inside a read watch is still reported as that break"""
    # No IRQ may come: the kernel reads the instruction one interrupts.
    m.fresh()
    m.set_bp(READ, CODE, 0xffff0000)
    m.write(CODE, struct.pack('<2I', NOP, BRK))
    m.start()
    m.stopped(BREAKPOINT, CODE + 4, BRK)
    equal(m.read(CODE, 8), struct.pack('<2I', NOP, BRK), 'the program')


@test
def bp_interrupts(m):
    """An armed watch survives the interrupts the monitor passes on"""
    m.fresh()
    code = VBLANK_ON + busy(0x40) + VBLANK_OFF + WATCHED[1:]
    m.write(VAR, b'\x78\x56\x34\x12' * 2)
    m.set_bp(READ, VAR)
    m.run(code)
    m.stopped(DATA_WATCH, CODE + 4 * (len(code) - 5), VAR)


@test
def bp_stop(m):
    """STOP with a watch armed, and the watch still armed after CONT"""
    if not m.caps & CAP_STOP:
        raise Skip('no MON_CAP_STOP')
    m.fresh()
    m.write(VAR, b'\x78\x56\x34\x12' * 2)
    m.set_bp(READ, VAR)
    code = VBLANK_ON + SPIN + WATCHED[1:]
    m.run(code)
    m.silent(0.3, 'a program that spins')
    m.send(STOP)
    m.stopped(INTERRUPT, a=0)
    poke_around(m)
    m.cont(CODE + 4 * len(VBLANK_ON + SPIN))
    m.stopped(DATA_WATCH, CODE + 4 * (len(code) - 5), VAR)


@test
def bp_own(m):
    """A program that uses DCIC itself finds it as it left it after a stop"""
    m.fresh()
    # DE, KD and UD: enabled, with nothing to break on.
    code = [lui(T0, 0x6080), mtc0(T0, 7), NOP, *VBLANK_ON, *busy(0x20), *VBLANK_OFF, mfc0(V0, 7), NOP, BRK,
            mfc0(V1, 7), NOP, EXIT]
    m.run(code)
    end = CODE + 4 * len(code)
    m.stopped(BREAKPOINT, end - 16, BRK)
    equal(m.regs()[V0], 0x60800000, 'DCIC after interrupts')
    m.read(VAR, 4)
    m.cont(end - 12)
    m.stopped(BREAKPOINT, end - 4, EXIT)
    equal(m.regs()[V1], 0x60800000, 'DCIC after a stop')
    m.run([mtc0(ZERO, 7), NOP, EXIT])
    m.stopped(BREAKPOINT, CODE + 8, EXIT)


@test
def bp_stale_status(m):
    """A status bit the program left in DCIC does not pass for an exec stop's"""
    m.fresh()
    # DE, KD, UD, and DA as if a watch had matched before.
    m.run([lui(T0, 0x6080), ori(T0, T0, 4), mtc0(T0, 7), NOP, BRK, NOP, NOP, NOP, EXIT])
    m.stopped(BREAKPOINT, CODE + 16, BRK)
    m.set_bp(EXEC, CODE + 24)
    m.cont(CODE + 20)
    m.stopped(BREAKPOINT, CODE + 24, 0)
    m.cont()
    m.stopped(BREAKPOINT, CODE + 32, EXIT)


def load_loader(m):
    """Load the retail loader's PS-EXE, and return its pc and gp."""
    if not m.args.loader:
        raise Skip('no --loader')
    with open(m.args.loader, 'rb') as f:
        exe = f.read()
    pc, gp, addr, size = struct.unpack_from('<4I', exe, 0x10)
    m.write(addr, exe[2048:2048 + size], LOAD)
    return pc, gp


@test
def bp_first_run(m):
    """What DCIC held when the monitor started is gone at the first RUN"""
    m.fresh()
    pc, gp = load_loader(m)
    m.run([lui(T0, 0x6080), mtc0(T0, 7), lui(T0, pc >> 16), ori(T0, T0, pc & 0xffff), jr(T0), NOP])
    m.expect(HELLO, 'the loader', 20)
    m.run([mfc0(V0, 7), NOP, BRK])
    m.stopped(BREAKPOINT, CODE + 8, BRK)
    equal(m.regs()[V0], 0, 'DCIC in the first program')


# The loaders built from this tree survive a lookup at address 0, so what
# guards that lookup itself is tests/slot-null.
@test
def loader_foreign_vector(m):
    """The retail loader starts under a 0x80 vector it does not know"""
    pc, gp = load_loader(m)
    if not m.read(0x22c, 1)[0] & 1:
        raise Skip('the kernel is not OpenBIOS, where the loader does not read the vector')
    vector = m.read(0x80, 16)
    w = struct.unpack('<4I', vector)
    equal([w[0] >> 16, w[1] >> 16, w[2]], [0x3c1a, 0x275a, 0x03400008], 'the 0x80 vector')
    handler = ((w[0] << 16) + ((w[1] & 0xffff) ^ 0x8000) - 0x8000) & 0xffffffff
    # The same jump, spelled `lui k0 / ori k0 / jr k0`.
    m.write(0x80, struct.pack('<4I', lui(26, handler >> 16), ori(26, 26, handler & 0xffff), 0x03400008, 0))
    m.start(pc, gp)
    words = m.expect(HELLO, 'the loader', 20)
    equal(words[0], 2, 'proto_ver')
    m.write(0x80, vector)
    m.run([BRK])
    m.stopped(BREAKPOINT, CODE, BRK)


def main():
    p = argparse.ArgumentParser(description='Test a running monitor against PROTOCOL.md.')
    p.add_argument('--emulator', action='store_true', help='the monitor runs in PCSX-Redux')
    p.add_argument('--dynarec', action='store_true', help='on its dynarec: no breakpoint and address error tests')
    p.add_argument('--loader', metavar='PS-EXE', help='monitor-retail.ps-exe, to start it from the monitor')
    p.add_argument('--reload', type=int, default=18, help='SIO1 reload in use, 0 for a link without a rate')
    p.add_argument('--timeout', type=float, default=5, help='seconds to wait for an answer')
    p.add_argument('port', help='serial port, or host:port')
    p.add_argument('test', nargs='*', help='only these: ' + ' '.join(f.__name__ for f in TESTS))
    args = p.parse_args()
    unknown = set(args.test) - {f.__name__ for f in TESTS}
    if unknown:
        p.error('no such test: ' + ' '.join(sorted(unknown)))

    m = Monitor(Link(args.port), args)
    if not m.recover(10):
        sys.exit('no monitor answers on ' + args.port)
    words = m.ping()
    print('monitor: protocol %d, caps %#x, BIOS %08x' % (words[0], words[1], rd32(words, 2)))
    count = dict.fromkeys(('PASS', 'FAIL', 'SKIP', 'LOST'), 0)
    lost = False
    for f in TESTS:
        if args.test and f.__name__ not in args.test:
            continue
        verdict, why = 'PASS', ''
        if lost:
            verdict, why = 'LOST', 'the monitor stopped answering'
        else:
            try:
                if args.dynarec and (f is fault or f.__name__.startswith('bp_')):
                    raise Skip('not in the dynarec')
                f(m)
            except Skip as e:
                verdict, why = 'SKIP', str(e)
            except Failure as e:
                verdict, why = 'FAIL', str(e)
                lost = not m.recover()
        count[verdict] += 1
        print('%s %s: %s%s' % (verdict, f.__name__, f.__doc__, '\n     ' + why if why else ''), flush=True)
    print('protocol: %(PASS)d passed, %(FAIL)d failed, %(LOST)d lost, %(SKIP)d skipped' % count)
    sys.exit(1 if count['FAIL'] or count['LOST'] or not count['PASS'] else 0)


if __name__ == '__main__':
    main()
