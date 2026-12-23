/*

MIT License

Copyright (c) 2026 PCSX-Redux authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

/*
 * SIO1's receive side: interrupt thresholds, parity and framing errors, RXEN,
 * overrun, plus CTRL bit 7 and the stop bit field of MODE.
 *
 * The bytes come from the host at the other end of the cable. The program
 * sends the frame the resident monitor sends for a PCinit break (see
 * monitor/PROTOCOL.md), the host answers with a GET_REGS frame of 11 known
 * bytes, 8N1, and the program then plays the monitor's part to the end of the
 * call. Bytes that are wrong in another format come from receiving that frame
 * with another MODE: with 7 data bits, bit 7 of each byte arrives where the
 * parity or stop bit is expected.
 *
 * The console text goes over the same port, so all readings are taken in
 * BEFORE_ALL and nothing prints until MODE, CTRL and BAUD are back.
 */

#include "common/hardware/hwregs.h"
#include "common/hardware/irq.h"
#include "common/syscalls/syscalls.h"

#ifndef PCSX_TESTS
#define PCSX_TESTS 0
#endif

#if PCSX_TESTS
#define CESTER_MAYBE_TEST CESTER_SKIP_TEST
#else
#define CESTER_MAYBE_TEST CESTER_TEST
#endif

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

#define SIO1_DATA HW_U8(0xbf801050)
#define SIO1_STAT HW_U32(0xbf801054)
#define SIO1_MODE HW_U16(0xbf801058)
#define SIO1_CTRL HW_U16(0xbf80105a)
#define SIO1_BAUD HW_U16(0xbf80105e)

#define STAT_TXRDY 0x001
#define STAT_RXRDY 0x002
#define STAT_TXU 0x004
#define STAT_PERROR 0x008
#define STAT_OE 0x010
#define STAT_FE 0x020
#define STAT_IRQ 0x200
#define CTRL_RXEN 0x0004
#define CTRL_ACK 0x0010
#define CTRL_BIT7 0x0080
#define CTRL_RXIEN 0x0800

#define MODE_8N1 0x4e
#define MODE_7N1 0x4a
#define MODE_7O1 0x5a
#define MODE_7E1 0x7a

#define MS 33868
#define FRAME 11

CESTER_BODY(
static const uint8_t s_frame[FRAME] = {0x00, 0xaa, 0x55, 0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x08, 0x00};

static uint16_t s_mode, s_ctrl, s_baud, s_restored[3];
static int s_linked = 1;

/* cycles since the last call, for steps under 65536 cycles */
static uint16_t s_last;
static inline uint32_t lap(void) {
    uint16_t now = COUNTERS[2].value;
    uint16_t d = now - s_last;
    s_last = now;
    return d;
}
static void wait(uint32_t cycles) {
    uint32_t t = 0;
    lap();
    while (t < cycles) t += lap();
}
/* SR bits "bits" all set within the time given */
static int waitFor(uint32_t bits, uint32_t cycles) {
    uint32_t t = 0;
    lap();
    while ((SIO1_STAT & bits) != bits) {
        t += lap();
        if (t > cycles) return 0;
    }
    return 1;
}

static void put(uint8_t b) {
    waitFor(STAT_TXRDY, 100 * MS);
    SIO1_DATA = b;
}
static uint32_t s_sum1, s_sum2;
static void putWord(uint16_t w) {
    put(w);
    put(w >> 8);
    s_sum1 += w;
    s_sum2 += s_sum1;
}
/* One monitor frame: 00h, 55AAh, type, length, words, Fletcher-32. */
static void sendFrame(uint16_t type, const uint16_t *words, unsigned n, unsigned zeros) {
    put(0);
    putWord(0x55aa);
    s_sum1 = s_sum2 = 0;
    putWord(type);
    putWord(n + zeros);
    for (unsigned i = 0; i < n; i++) putWord(words[i]);
    for (unsigned i = 0; i < zeros; i++) putWord(0);
    uint32_t sum = ((s_sum2 % 65535) << 16) | (s_sum1 % 65535);
    putWord(sum);
    putWord(sum >> 16);
    waitFor(STAT_TXU, 100 * MS);
}

/* Reads bytes until the line has been quiet for 2 ms. */
static unsigned swallow(uint32_t first, uint8_t *data) {
    unsigned n = 0;
    while (n < 32 && waitFor(STAT_RXRDY, n ? 2 * MS : first)) data[n++] = SIO1_DATA;
    return n;
}
static void reset(void) {
    SIO1_CTRL = 0x40;
    SIO1_MODE = MODE_8N1;
    SIO1_BAUD = s_baud;
    SIO1_CTRL = 0x27;
}

/* Asks for the GET_REGS frame, with the port set up to receive it. */
static void ask(uint16_t mode, uint16_t ctrl) {
    static const uint16_t stopped[7] = {1, 0, 0x8000, (0x101 << 6) | 0x0d, 0, 0, 0};
    sendFrame(0x81, stopped, 7, 0);
    SIO1_MODE = mode;
    SIO1_CTRL = ctrl;
    for (unsigned i = 0; i < 16 && (SIO1_STAT & STAT_RXRDY); i++) (void)SIO1_DATA;
    SIO1_CTRL = ctrl | CTRL_ACK;
    (void)SIO1_STAT;
    IREG = ~IRQ_SIO;
}

/* Answers GET_REGS, then acknowledges two SET_REG and one CONT. "stale" is how
 * many bytes from before this call come out in front of the first SET_REG. */
static unsigned s_nextCount;
static uint8_t s_next[64];
static void acknowledge(void) {
    uint8_t data[32];
    sendFrame(0x40, 0, 0, 0);
    if (swallow(1500 * MS, data) != 17) s_linked = 0;
    sendFrame(0x40, 0, 0, 0);
    if (swallow(1500 * MS, data) != FRAME) s_linked = 0;
    sendFrame(0x40, 0, 0, 0);
}
static void answer(unsigned stale) {
    sendFrame(0x42, 0, 0, 76);
    s_nextCount = swallow(1500 * MS, s_next);
    if (stale && s_nextCount == stale) s_nextCount += swallow(1500 * MS, s_next + stale);
    if (s_nextCount != 17 + stale) s_linked = 0;
    acknowledge();
}
static void finish(void) {
    reset();
    answer(0);
}

struct Byte {
    uint16_t sr;    /* SR bits 0-9 with the byte in the FIFO */
    uint16_t after; /* the same once the byte is read and the errors acknowledged */
    uint8_t data;
};
struct Bytes {
    unsigned n;
    uint16_t off; /* SR after CTRL.RXEN is cleared, with no acknowledge */
    struct Byte b[16];
};
/* Receives the frame byte by byte. */
static void listen(struct Bytes *r, uint16_t mode, uint16_t ctrl, int ack) {
    ask(mode, ctrl);
    r->n = 0;
    while (r->n < 16 && waitFor(STAT_RXRDY, r->n ? 2 * MS : 300 * MS)) {
        struct Byte *b = &r->b[r->n++];
        wait(300);
        b->sr = SIO1_STAT & 0x3ff;
        b->data = SIO1_DATA;
        if (ack) SIO1_CTRL = ctrl | CTRL_ACK;
        b->after = SIO1_STAT & 0x3ff;
    }
    SIO1_CTRL = ctrl & ~CTRL_RXEN;
    (void)SIO1_CTRL;
    r->off = SIO1_STAT & 0x3ff;
    finish();
}

struct Threshold {
    uint32_t cycles; /* from the first byte to the interrupt */
    uint16_t before; /* SR on the read before the one with bit 9 set */
    uint16_t sr;
    int early;       /* I_STAT bit 8 seen before SR bit 9 */
    int istat;
    unsigned count;  /* bytes in the FIFO right after the interrupt */
    unsigned total;
    uint8_t data[16];
};
static void threshold(struct Threshold *r, unsigned bufsz) {
    uint16_t ctrl = 0x27 | CTRL_RXIEN | (bufsz << 8);
    ask(MODE_8N1, ctrl);
    uint32_t t = 0;
    uint32_t sr = 0;
    r->before = 0;
    r->early = 0;
    waitFor(STAT_RXRDY, 300 * MS);
    lap();
    while (t < 3 * MS) {
        int istat = !!(IREG & IRQ_SIO);
        sr = SIO1_STAT & 0x3ff;
        if (sr & STAT_IRQ) break;
        r->before = sr;
        r->early |= istat;
        t += lap();
    }
    t += lap();
    r->istat = !!(IREG & IRQ_SIO);
    r->cycles = t;
    r->sr = sr;
    unsigned n = 0;
    while (n < 16 && (SIO1_STAT & STAT_RXRDY)) r->data[n++] = SIO1_DATA;
    r->count = n;
    while (n < 16 && waitFor(STAT_RXRDY, 2 * MS)) r->data[n++] = SIO1_DATA;
    r->total = n;
    finish();
}

/* Lets the frame fill the FIFO, writes CTRL, and drains what is left. */
struct Full {
    uint16_t full;    /* SR with the frame in */
    uint16_t written; /* after CTRL = first value */
    uint16_t again;   /* after CTRL = 0027h */
    uint16_t empty;   /* after the FIFO is drained */
    uint16_t acked;
    unsigned n;
    uint8_t data[16];
};
static void full(struct Full *r, uint16_t ctrl) {
    ask(MODE_8N1, 0x27);
    waitFor(STAT_RXRDY, 100 * MS);
    wait(3 * MS);
    r->full = SIO1_STAT & 0x3ff;
    SIO1_CTRL = ctrl;
    (void)SIO1_CTRL;
    r->written = SIO1_STAT & 0x3ff;
    SIO1_CTRL = 0x27;
    (void)SIO1_CTRL;
    r->again = SIO1_STAT & 0x3ff;
    r->n = 0;
    while (r->n < 16 && (SIO1_STAT & STAT_RXRDY)) r->data[r->n++] = SIO1_DATA;
    r->empty = SIO1_STAT & 0x3ff;
    SIO1_CTRL = 0x27 | CTRL_ACK;
    r->acked = SIO1_STAT & 0x3ff;
    finish();
}

/* Reads two of the next 17 bytes and leaves the other 15 to a FIFO of 8. The
 * 8th, 9th and 10th of those are FFh and the last one is 00h. */
static struct {
    uint16_t sr;
    unsigned n;
    uint8_t first[2];
    uint8_t data[16];
} s_over;
static void overrun(void) {
    uint8_t data[32];
    ask(MODE_8N1, 0x27);
    if (swallow(300 * MS, data) != FRAME) s_linked = 0;
    sendFrame(0x42, 0, 0, 76);
    for (unsigned i = 0; i < 2; i++) {
        waitFor(STAT_RXRDY, 1500 * MS);
        s_over.first[i] = SIO1_DATA;
    }
    wait(3 * MS);
    s_over.sr = SIO1_STAT & 0x3ff;
    while (s_over.n < 16 && (SIO1_STAT & STAT_RXRDY)) s_over.data[s_over.n++] = SIO1_DATA;
    reset();
    acknowledge();
}

/* Leaves the end of the frame unread, does something to the receiver, and
 * records what the FIFO gives once the next 17 bytes have come in. */
enum { C_KEEP, C_RXEN, C_RXEN_LONG, C_RXEN_READ, C_RESET, C_FULL, C_OFF, C_MIDDLE, CUTS };
static const struct {
    uint8_t read;   /* bytes of the frame read before the cut */
    uint8_t before; /* SR bits 1 and 4 before it */
    uint8_t from;   /* bytes of the frame that come out after it: the first, and how many */
    uint8_t stale;
} s_cuts[CUTS] = {
    [C_KEEP] = {6, STAT_RXRDY, 6, 5},
    [C_RXEN] = {6, STAT_RXRDY, 6, 5},
    [C_RXEN_LONG] = {6, STAT_RXRDY, 6, 5},
    [C_RXEN_READ] = {6, STAT_RXRDY, 8, 3},
    [C_RESET] = {6, STAT_RXRDY, 0, 0},
    /* The next byte replaces the 8th entry, as in any overrun. */
    [C_FULL] = {0, STAT_RXRDY | STAT_OE, 0, 7},
    /* RXEN is clear while the whole frame arrives. */
    [C_OFF] = {0, 0, 0, 0},
    /* RXEN is cleared in the middle of the 4th byte. */
    [C_MIDDLE] = {0, STAT_RXRDY, 0, 3},
};
struct Cut {
    uint16_t before;
    uint16_t after;
    uint8_t read[2];
    unsigned n;
    uint8_t data[32];
};
static void cut(struct Cut *r, int how) {
    ask(MODE_8N1, how == C_OFF ? 0x23 : 0x27);
    for (unsigned i = 0; i < s_cuts[how].read; i++) {
        waitFor(STAT_RXRDY, 300 * MS);
        (void)SIO1_DATA;
    }
    if (how == C_OFF) {
        wait(100 * MS);
    } else {
        waitFor(STAT_RXRDY, 300 * MS);
        wait(how == C_MIDDLE ? 25 * 16 * s_baud : 3 * MS);
    }
    r->before = SIO1_STAT & 0x3ff;
    if (how == C_RESET) {
        reset();
    } else if (how != C_KEEP) {
        SIO1_CTRL = 0x23;
        (void)SIO1_CTRL;
        if (how == C_RXEN_READ) for (unsigned i = 0; i < 2; i++) r->read[i] = SIO1_DATA;
        if (how == C_RXEN_LONG || how == C_MIDDLE) wait(3 * MS);
        SIO1_CTRL = 0x27;
        (void)SIO1_CTRL;
    }
    r->after = SIO1_STAT & 0x3ff;
    answer(s_cuts[how].stale);
    r->n = s_nextCount;
    for (unsigned i = 0; i < 32; i++) r->data[i] = s_next[i];
}

/* Cycles from a write to an idle transmitter until SR bit 2 is set. The data
 * is all ones, which the host sees as one FFh whatever the format. */
static uint32_t sendTime(uint16_t mode, uint16_t ctrl, unsigned bytes) {
    uint32_t best = 0xffffffff;
    for (unsigned i = 0; i < 4; i++) {
        SIO1_MODE = mode;
        SIO1_CTRL = ctrl;
        wait(MS);
        uint32_t t = 0;
        lap();
        SIO1_DATA = 0xff;
        for (unsigned k = 1; k < bytes; k++) {
            while (!(SIO1_STAT & STAT_TXRDY) && t < MS) t += lap();
            SIO1_DATA = 0xff;
        }
        while (!(SIO1_STAT & STAT_TXU) && t < MS) t += lap();
        t += lap();
        if (t < best) best = t;
    }
    return best;
}

static struct Threshold s_threshold[4];
enum { L_8N1, L_7N1, L_7O1, L_7E1, L_7N1_STICKY, L_7O1_STICKY, L_SB0, L_SB1, L_SB2, L_SB3, L_BIT7, LISTENS };
static struct Bytes s_listen[LISTENS];
static const struct { const char *name; uint16_t mode; uint16_t ctrl; int ack; } s_formats[LISTENS] = {
    {"8N1", MODE_8N1, 0x27, 1}, {"7N1", MODE_7N1, 0x27, 1}, {"7O1", MODE_7O1, 0x27, 1}, {"7E1", MODE_7E1, 0x27, 1},
    {"7N1 no ack", MODE_7N1, 0x27, 0}, {"7O1 no ack", MODE_7O1, 0x27, 0},
    {"8N SB=0", 0x0e, 0x27, 1}, {"8N SB=1", 0x4e, 0x27, 1}, {"8N SB=2", 0x8e, 0x27, 1}, {"8N SB=3", 0xce, 0x27, 1},
    {"8N1 CTRL bit 7", MODE_8N1, 0xa7, 1},
};
enum { F_KEEP, F_CLEAR, FULLS };
static struct Full s_full[FULLS];
static uint32_t s_time[4][4][2];
static uint32_t s_timeParity[4];
static uint32_t s_timeBit7;
static uint16_t s_echo[2];
static uint16_t s_bit7[2][4][3];
static uint16_t s_bit7Kept[2];
static struct Cut s_cut[CUTS];
static uint16_t s_stopped[3];

static int s_interruptsWereEnabled;
)

CESTER_BEFORE_ALL(sio1_rx,
    s_interruptsWereEnabled = enterCriticalSection();
    uint32_t imask = IMASK;
    IMASK = 0;
    uint16_t timer = COUNTERS[2].mode & 0x3ff;
    COUNTERS[2].mode = 0;
    waitFor(STAT_TXRDY | STAT_TXU, 100 * MS);
    s_mode = SIO1_MODE;
    s_ctrl = SIO1_CTRL;
    s_baud = SIO1_BAUD;
#if !PCSX_TESTS
    for (unsigned i = 0; i < 4 && s_linked; i++) threshold(&s_threshold[i], i);
    for (unsigned i = 0; i < LISTENS && s_linked; i++) listen(&s_listen[i], s_formats[i].mode, s_formats[i].ctrl, s_formats[i].ack);
    if (s_linked) full(&s_full[F_KEEP], 0x27);
    if (s_linked) full(&s_full[F_CLEAR], 0x23);
    if (s_linked) overrun();
    for (unsigned i = 0; i < CUTS && s_linked; i++) cut(&s_cut[i], i);
#endif
    /* factor 0: a byte is written, then the factor goes back to 16 */
    SIO1_MODE = 0x4c;
    s_stopped[0] = SIO1_STAT & 0x3ff;
    SIO1_DATA = 0xff;
    wait(20 * MS);
    s_stopped[1] = SIO1_STAT & 0x3ff;
    SIO1_MODE = MODE_8N1;
    wait(20 * MS);
    s_stopped[2] = SIO1_STAT & 0x3ff;
    for (unsigned len = 0; len < 4; len++) for (unsigned sb = 0; sb < 4; sb++) {
        uint16_t mode = (sb << 6) | (len << 2) | 2;
        for (unsigned n = 0; n < 2; n++) s_time[len][sb][n] = sendTime(mode, 0x27, n + 1);
    }
    for (unsigned sb = 0; sb < 4; sb++) s_timeParity[sb] = sendTime((sb << 6) | 0x1e, 0x27, 1);
    for (unsigned i = 0; i < 2; i++) {
        uint32_t t = sendTime(MODE_8N1, i ? 0xa7 : 0x27, 1);
        if (i) s_timeBit7 = t;
        wait(MS);
        s_echo[i] = SIO1_STAT & 0x3ff;
    }
    /* CTRL bit 7: written with each baud factor, then the factor changed, then written as zero */
    for (unsigned b = 0; b < 2; b++) for (unsigned f = 0; f < 4; f++) {
        uint16_t ctrl = b ? 0xa7 : 0x27;
        SIO1_CTRL = 0x27;
        SIO1_MODE = 0x4c | f;
        SIO1_CTRL = ctrl;
        s_bit7[b][f][0] = SIO1_CTRL;
        SIO1_MODE = 0x4c | (f ? 0 : 2);
        s_bit7[b][f][1] = SIO1_CTRL;
        SIO1_MODE = 0x4c | f;
        s_bit7[b][f][2] = SIO1_CTRL;
    }
    SIO1_MODE = 0x4e;
    SIO1_CTRL = 0xa7;
    SIO1_MODE = 0x4d;
    s_bit7Kept[0] = SIO1_CTRL;
    SIO1_MODE = 0x4f;
    s_bit7Kept[1] = SIO1_CTRL;
    SIO1_CTRL = 0x40;
    SIO1_MODE = s_mode;
    SIO1_BAUD = s_baud;
    SIO1_CTRL = s_ctrl | CTRL_ACK;
    SIO1_CTRL = s_ctrl;
    IREG = ~IRQ_SIO;
    s_restored[0] = SIO1_MODE;
    s_restored[1] = SIO1_CTRL;
    s_restored[2] = SIO1_BAUD;
    COUNTERS[2].mode = timer;
    IMASK = imask;
    wait(20 * MS);
    ramsyscall_printf("\nOBS mode %04x ctrl %04x baud %04x linked %d\n", s_mode, s_ctrl, s_baud, s_linked);
    ramsyscall_printf("OBS factor 0: sr %03x, byte written %03x, factor 16 %03x; bit 7 kept %04x %04x\n", s_stopped[0], s_stopped[1], s_stopped[2], s_bit7Kept[0], s_bit7Kept[1]);
    for (unsigned i = 0; i < CUTS; i++) {
        struct Cut *r = &s_cut[i];
        ramsyscall_printf("OBS cut %d: sr %03x -> %03x, read %02x %02x, then %d bytes:", i, r->before, r->after, r->read[0], r->read[1], r->n);
        for (unsigned k = 0; k < r->n && k < 32; k++) ramsyscall_printf(" %02x", r->data[k]);
        ramsyscall_printf("\n");
    }
    for (unsigned i = 0; i < 4; i++) {
        struct Threshold *r = &s_threshold[i];
        ramsyscall_printf("OBS BUFSZ %d: irq %d cycles after the 1st byte, sr %03x -> %03x istat8 %d -> %d, %d in fifo, %d in all:", i, r->cycles, r->before, r->sr, r->early, r->istat, r->count, r->total);
        for (unsigned k = 0; k < r->total; k++) ramsyscall_printf(" %02x", r->data[k]);
        ramsyscall_printf("\n");
    }
    for (unsigned i = 0; i < LISTENS; i++) {
        ramsyscall_printf("OBS receive %s: %d bytes, rxen off %03x:", s_formats[i].name, s_listen[i].n, s_listen[i].off);
        for (unsigned k = 0; k < s_listen[i].n; k++) ramsyscall_printf(" %02x/%03x/%03x", s_listen[i].b[k].data, s_listen[i].b[k].sr, s_listen[i].b[k].after);
        ramsyscall_printf("\n");
    }
    for (unsigned i = 0; i < FULLS; i++) {
        struct Full *r = &s_full[i];
        ramsyscall_printf("OBS full %d: sr %03x, ctrl %03x, ctrl again %03x, drained %03x, ack %03x, %d bytes:", i, r->full, r->written, r->again, r->empty, r->acked, r->n);
        for (unsigned k = 0; k < r->n; k++) ramsyscall_printf(" %02x", r->data[k]);
        ramsyscall_printf("\n");
    }
    ramsyscall_printf("OBS overrun: read %02x %02x, sr %03x, %d bytes:", s_over.first[0], s_over.first[1], s_over.sr, s_over.n);
    for (unsigned k = 0; k < s_over.n; k++) ramsyscall_printf(" %02x", s_over.data[k]);
    ramsyscall_printf("\n");
    for (unsigned len = 0; len < 4; len++) for (unsigned sb = 0; sb < 4; sb++) ramsyscall_printf("OBS send %d bits SB=%d: %d, two %d\n", len + 5, sb, s_time[len][sb][0], s_time[len][sb][1]);
    ramsyscall_printf("OBS send 8 bits + parity SB=0-3: %d %d %d %d\n", s_timeParity[0], s_timeParity[1], s_timeParity[2], s_timeParity[3]);
    ramsyscall_printf("OBS send with CTRL bit 7: %d, sr after %03x, without %03x\n", s_timeBit7, s_echo[1], s_echo[0]);
    for (unsigned b = 0; b < 2; b++) for (unsigned f = 0; f < 4; f++) ramsyscall_printf("OBS ctrl bit 7=%d factor %d: %04x, factor changed %04x, back %04x\n", b, f, s_bit7[b][f][0], s_bit7[b][f][1], s_bit7[b][f][2]);
)

CESTER_AFTER_ALL(sio1_rx,
    if (s_interruptsWereEnabled) leaveCriticalSection();
)

CESTER_TEST(sio1_registers_restored, sio1_rx,
    cester_assert_uint_eq(s_mode, s_restored[0]);
    cester_assert_uint_eq(s_ctrl, s_restored[1]);
    cester_assert_uint_eq(s_baud, s_restored[2]);
)

CESTER_MAYBE_TEST(the_host_answered_every_call, sio1_rx,
    cester_assert_int_eq(1, s_linked);
)

/* RXIEN raises SR bit 9 and I_STAT bit 8 when the FIFO reaches 1, 2, 4 or 8 bytes. */
CESTER_MAYBE_TEST(rx_interrupt_at_1_2_4_8_bytes, sio1_rx,
    for (unsigned i = 0; i < 4; i++) {
        struct Threshold *r = &s_threshold[i];
        cester_assert_uint_eq(0, r->before & STAT_IRQ);
        if (i) cester_assert_uint_eq(STAT_RXRDY, r->before & STAT_RXRDY);
        cester_assert_uint_eq(STAT_IRQ, r->sr & (STAT_IRQ | STAT_OE));
        cester_assert_int_eq(0, r->early);
        cester_assert_int_eq(1, r->istat);
        /* The host leaves less than half a bit between two bytes. */
        cester_assert_uint_ge(r->cycles + 200, i ? ((1u << i) - 1) * 160 * s_baud : 0);
        cester_assert_uint_le(r->cycles, ((1u << i) - 1) * 168 * s_baud + 200);
        cester_assert_uint_eq(1u << i, r->count);
        cester_assert_uint_eq(FRAME, r->total);
        for (unsigned k = 0; k < FRAME; k++) cester_assert_uint_eq(s_frame[k], r->data[k]);
    }
)

/* With 7 data bits, bit 7 of each byte is taken as the parity bit. The bytes
 * that are wrong in one parity are right in the other, and all are stored. */
CESTER_MAYBE_TEST(bytes_with_a_parity_error_are_stored, sio1_rx,
    for (unsigned p = 0; p < 2; p++) {
        struct Bytes *r = &s_listen[p ? L_7E1 : L_7O1];
        cester_assert_uint_eq(FRAME, r->n);
        for (unsigned k = 0; k < FRAME; k++) {
            unsigned odd = 0;
            for (unsigned b = s_frame[k]; b; b >>= 1) odd ^= b & 1;
            uint32_t want = odd == p ? STAT_PERROR : 0;
            cester_assert_uint_eq(s_frame[k] & 0x7f, r->b[k].data);
            cester_assert_uint_eq(STAT_RXRDY | want, r->b[k].sr & (STAT_RXRDY | STAT_PERROR | STAT_OE | STAT_FE));
            cester_assert_uint_eq(0, r->b[k].after & (STAT_RXRDY | STAT_PERROR));
        }
    }
)

/* With 7 data bits and no parity, a clear bit 7 arrives in place of the stop
 * bit. The byte is stored, and the low level already counts as the next start
 * bit, so AAh after 00h comes out as 29h. */
CESTER_MAYBE_TEST(bytes_with_a_bad_stop_bit_are_stored, sio1_rx,
    static const uint8_t data[4] = {0x00, 0x29, 0x2b, 0x45};
    static const uint8_t error[4] = {STAT_FE, 0, 0, STAT_FE};
    for (unsigned k = 0; k < 4; k++) {
        struct Byte *b = &s_listen[L_7N1].b[k];
        cester_assert_uint_eq(data[k], b->data);
        cester_assert_uint_eq(STAT_RXRDY | error[k], b->sr & (STAT_RXRDY | STAT_PERROR | STAT_OE | STAT_FE));
        cester_assert_uint_eq(0, b->after & (STAT_RXRDY | STAT_FE));
    }
    for (unsigned k = 0; k < FRAME; k++) {
        cester_assert_uint_eq(s_frame[k], s_listen[L_8N1].b[k].data);
        cester_assert_uint_eq(STAT_RXRDY, s_listen[L_8N1].b[k].sr & (STAT_RXRDY | STAT_PERROR | STAT_OE | STAT_FE));
    }
)

/* Without an acknowledge the flags stay up over good bytes, and also when RXEN is cleared. */
CESTER_MAYBE_TEST(error_flags_stay_until_acknowledged, sio1_rx,
    for (unsigned k = 0; k < FRAME; k++) {
        cester_assert_uint_eq(STAT_FE, s_listen[L_7N1_STICKY].b[k].after & (STAT_FE | STAT_PERROR));
        cester_assert_uint_eq(STAT_PERROR, s_listen[L_7O1_STICKY].b[k].after & (STAT_FE | STAT_PERROR));
    }
    cester_assert_uint_eq(STAT_FE, s_listen[L_7N1_STICKY].off & (STAT_FE | STAT_PERROR));
    cester_assert_uint_eq(STAT_PERROR, s_listen[L_7O1_STICKY].off & (STAT_FE | STAT_PERROR));
)

/* Each byte that arrives with 8 unread ones replaces the 8th entry. */
CESTER_MAYBE_TEST(overrun_replaces_the_last_entry, sio1_rx,
    struct Full *r = &s_full[F_KEEP];
    cester_assert_uint_eq(STAT_RXRDY | STAT_OE, r->full & (STAT_RXRDY | STAT_OE));
    cester_assert_uint_eq(8, r->n);
    for (unsigned k = 0; k < 7; k++) cester_assert_uint_eq(s_frame[k], r->data[k]);
    cester_assert_uint_eq(s_frame[FRAME - 1], r->data[7]);
    cester_assert_uint_eq(STAT_OE, r->empty & (STAT_RXRDY | STAT_OE));
    cester_assert_uint_eq(0, r->acked & (STAT_RXRDY | STAT_OE));
    static const uint8_t data[8] = {0x55, 0x05, 0x00, 0x03, 0x00, 0x02, 0x00, 0x00};
    cester_assert_uint_eq(0x00, s_over.first[0]);
    cester_assert_uint_eq(0xaa, s_over.first[1]);
    cester_assert_uint_eq(STAT_RXRDY | STAT_OE, s_over.sr & (STAT_RXRDY | STAT_OE));
    cester_assert_uint_eq(8, s_over.n);
    for (unsigned k = 0; k < 8; k++) cester_assert_uint_eq(data[k], s_over.data[k]);
)

/* Clearing RXEN takes RXRDY and the overrun flag down, and they stay down when
 * it is set again. */
CESTER_MAYBE_TEST(clearing_rxen_clears_the_flags, sio1_rx,
    struct Full *r = &s_full[F_CLEAR];
    cester_assert_uint_eq(STAT_RXRDY | STAT_OE, r->full & (STAT_RXRDY | STAT_OE));
    cester_assert_uint_eq(0, r->written & (STAT_RXRDY | STAT_OE));
    cester_assert_uint_eq(0, r->again & (STAT_RXRDY | STAT_OE));
)

/* The unread bytes are still in the FIFO after that: they come out in front of
 * the next byte received. Only a port reset removes them. Bytes that arrive
 * while RXEN is clear are lost: they never come out. */
CESTER_MAYBE_TEST(clearing_rxen_keeps_unread_bytes, sio1_rx,
    static const uint8_t next[17] = {0x00, 0xaa, 0x55, 0x05, 0x00, 0x03, 0x00, 0x02, 0x00, 0xff, 0xff, 0xff, 0xff, 0x0a, 0x00, 0x2b, 0x00};
    for (unsigned i = 0; i < CUTS; i++) {
        struct Cut *r = &s_cut[i];
        unsigned stale = s_cuts[i].stale;
        cester_assert_uint_eq(s_cuts[i].before, r->before & (STAT_RXRDY | STAT_OE));
        cester_assert_uint_eq(i == C_KEEP ? STAT_RXRDY : 0, r->after & (STAT_RXRDY | STAT_OE));
        cester_assert_uint_eq(17 + stale, r->n);
        for (unsigned k = 0; k < stale; k++) cester_assert_uint_eq(s_frame[s_cuts[i].from + k], r->data[k]);
        for (unsigned k = 0; k < 17; k++) cester_assert_uint_eq(next[k], r->data[stale + k]);
    }
    for (unsigned k = 0; k < 2; k++) cester_assert_uint_eq(s_frame[6 + k], s_cut[C_RXEN_READ].read[k]);
)

/* SB = 0 sends one stop bit like SB = 1. The receiver only looks at one. */
CESTER_MAYBE_TEST(stop_bit_field, sio1_rx,
    int bit = 16 * s_baud;
    static const uint8_t halves[4] = {0, 0, 1, 2};
    for (unsigned len = 0; len < 4; len++) {
        for (unsigned sb = 0; sb < 4; sb++) {
            int extra = s_time[len][sb][0] - s_time[len][1][0];
            cester_assert_int_ge(extra, halves[sb] * bit / 2 - bit / 4);
            cester_assert_int_le(extra, halves[sb] * bit / 2 + bit / 4);
        }
        for (unsigned sb = 0; sb < 2; sb++) {
            int one = s_time[len][sb][1] - s_time[len][sb][0];
            cester_assert_int_ge(one, (len + 7) * bit - bit / 3);
            cester_assert_int_le(one, (len + 7) * bit + bit / 3);
        }
    }
    for (unsigned i = L_SB0; i <= L_SB3; i++) {
        cester_assert_uint_eq(FRAME, s_listen[i].n);
        for (unsigned k = 0; k < FRAME; k++) {
            cester_assert_uint_eq(s_frame[k], s_listen[i].b[k].data);
            cester_assert_uint_eq(STAT_RXRDY, s_listen[i].b[k].sr & (STAT_RXRDY | STAT_PERROR | STAT_OE | STAT_FE));
        }
    }
)

/* CTRL bit 7 can be set while the baud factor is not 0. Factor 0 clears it. */
CESTER_MAYBE_TEST(ctrl_bit_7_needs_a_baud_factor, sio1_rx,
    for (unsigned f = 0; f < 4; f++) {
        cester_assert_uint_eq(0x27, s_bit7[0][f][0]);
        cester_assert_uint_eq(f ? 0xa7 : 0x27, s_bit7[1][f][0]);
        cester_assert_uint_eq(0x27, s_bit7[1][f][1]);
        cester_assert_uint_eq(0x27, s_bit7[1][f][2]);
    }
    cester_assert_uint_eq(0xa7, s_bit7Kept[0]);
    cester_assert_uint_eq(0xa7, s_bit7Kept[1]);
)

/* It is no loopback and changes neither the send time nor what is received. */
CESTER_MAYBE_TEST(ctrl_bit_7_changes_nothing_else, sio1_rx,
    int bit = 16 * s_baud;
    int extra = s_timeBit7 - s_time[3][1][0];
    cester_assert_int_ge(extra, -bit / 4);
    cester_assert_int_le(extra, bit / 4);
    cester_assert_uint_eq(s_echo[0], s_echo[1]);
    cester_assert_uint_eq(0, s_echo[1] & STAT_RXRDY);
    cester_assert_uint_eq(FRAME, s_listen[L_BIT7].n);
    for (unsigned k = 0; k < FRAME; k++) {
        cester_assert_uint_eq(s_frame[k], s_listen[L_BIT7].b[k].data);
        cester_assert_uint_eq(s_listen[L_8N1].b[k].sr, s_listen[L_BIT7].b[k].sr);
    }
)

/* Factor 0 stops the transmitter. A byte written then goes out once the factor is set. */
CESTER_MAYBE_TEST(factor_0_stops_the_transmitter, sio1_rx,
    cester_assert_uint_eq(STAT_TXRDY | STAT_TXU, s_stopped[0] & (STAT_TXRDY | STAT_TXU));
    cester_assert_uint_eq(0, s_stopped[1] & (STAT_TXRDY | STAT_TXU));
    cester_assert_uint_eq(STAT_TXRDY | STAT_TXU, s_stopped[2] & (STAT_TXRDY | STAT_TXU));
)
