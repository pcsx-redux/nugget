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

# GTE (COP2) for assembly: register numbers, register moves by name, and the
# GTE commands as macros. The names and encodings are those of cop2.h, which a
# .S file can also include for the same constants.
#
#   .include "common/hardware/cop2.inc"
#       lwgte   COP2_VXY0, 0($a0)
#       lwgte   COP2_VZ0, 4($a0)
#       rtps    1, 0
#       mfgte   $v0, COP2_SXY2
#
# Every macro emits exactly one instruction and inserts no padding: the
# delays the GTE needs between a register write, a command and a read are the
# caller's to schedule.

# Data registers (mtc2/mfc2, lwc2/swc2)
.set COP2_VXY0,   0
.set COP2_VZ0,    1
.set COP2_VXY1,   2
.set COP2_VZ1,    3
.set COP2_VXY2,   4
.set COP2_VZ2,    5
.set COP2_RGBC,   6
.set COP2_OTZ,    7
.set COP2_IR0,    8
.set COP2_IR1,    9
.set COP2_IR2,    10
.set COP2_IR3,    11
.set COP2_SXY0,   12
.set COP2_SXY1,   13
.set COP2_SXY2,   14
.set COP2_SXYP,   15
.set COP2_SZ0,    16
.set COP2_SZ1,    17
.set COP2_SZ2,    18
.set COP2_SZ3,    19
.set COP2_RGB0,   20
.set COP2_RGB1,   21
.set COP2_RGB2,   22
.set COP2_RES1,   23
.set COP2_MAC0,   24
.set COP2_MAC1,   25
.set COP2_MAC2,   26
.set COP2_MAC3,   27
.set COP2_IRGB,   28
.set COP2_ORGB,   29
.set COP2_LZCS,   30
.set COP2_LZCR,   31

# Control registers (ctc2/cfc2)
.set COP2_R11R12, 0
.set COP2_R13R21, 1
.set COP2_R22R23, 2
.set COP2_R31R32, 3
.set COP2_R33,    4
.set COP2_TRX,    5
.set COP2_TRY,    6
.set COP2_TRZ,    7
.set COP2_L11L12, 8
.set COP2_L13L21, 9
.set COP2_L22L23, 10
.set COP2_L31L32, 11
.set COP2_L33,    12
.set COP2_RBK,    13
.set COP2_GBK,    14
.set COP2_BBK,    15
.set COP2_LR1LR2, 16
.set COP2_LR3LG1, 17
.set COP2_LG2LG3, 18
.set COP2_LB1LB2, 19
.set COP2_LB3,    20
.set COP2_RFC,    21
.set COP2_GFC,    22
.set COP2_BFC,    23
.set COP2_OFX,    24
.set COP2_OFY,    25
.set COP2_H,      26
.set COP2_DQA,    27
.set COP2_DQB,    28
.set COP2_ZSF3,   29
.set COP2_ZSF4,   30
.set COP2_FLAG,   31

# Register moves taking a register number, so the names above can be used:
#   mtgte/mfgte/ctgte/cfgte <cpu register>, <gte register>
#   lwgte/swgte <gte register>, <offset>(<base>)
# gas does not evaluate a register operand, so the number is evaluated with
# .altmacro and the instruction built from it. These macros leave the
# assembler in .noaltmacro mode.

.macro _cop2_move insn, cpu, n
    \insn \cpu, $\n
.endm

.macro _cop2_mem insn, n, addr
    \insn $\n, \addr
.endm

.macro mtgte cpu, reg
    .altmacro
    _cop2_move mtc2, \cpu, %(\reg)
    .noaltmacro
.endm

.macro mfgte cpu, reg
    .altmacro
    _cop2_move mfc2, \cpu, %(\reg)
    .noaltmacro
.endm

.macro ctgte cpu, reg
    .altmacro
    _cop2_move ctc2, \cpu, %(\reg)
    .noaltmacro
.endm

.macro cfgte cpu, reg
    .altmacro
    _cop2_move cfc2, \cpu, %(\reg)
    .noaltmacro
.endm

.macro lwgte reg, addr
    .altmacro
    _cop2_mem lwc2, %(\reg), \addr
    .noaltmacro
.endm

.macro swgte reg, addr
    .altmacro
    _cop2_mem swc2, %(\reg), \addr
    .noaltmacro
.endm

# Commands. Same fields as cop2.h: sf is the shift flag (1 = shift right 12),
# lm the limit flag (1 = clamp IR to 0..0x7fff); mvmva also takes the matrix,
# vector and translation selects (COP2_MX_*, COP2_V_*, COP2_CV_* in cop2.h:
# 0..3 each). The upper bits carry Sony's instruction number, as in cop2.h.

.macro _cop2_op fake, sf, mx, v, cv, lm, fn
    cop2 (((\fake) << 20) | ((\sf) << 19) | ((\mx) << 17) | ((\v) << 15) | ((\cv) << 13) | ((\lm) << 10) | (\fn))
.endm

.macro rtps sf:req, lm:req
    _cop2_op 1, \sf, 0, 0, 0, \lm, 0x01
.endm

.macro rtpt sf:req, lm:req
    _cop2_op 2, \sf, 0, 0, 0, \lm, 0x30
.endm

.macro op sf:req, lm:req
    _cop2_op 23, \sf, 0, 0, 0, \lm, 0x0c
.endm

.macro dpcs sf:req, lm:req
    _cop2_op 7, \sf, 0, 0, 0, \lm, 0x10
.endm

.macro dpct sf:req, lm:req
    _cop2_op 15, \sf, 0, 0, 0, \lm, 0x2a
.endm

.macro dcpl sf:req, lm:req
    _cop2_op 6, \sf, 0, 0, 0, \lm, 0x29
.endm

.macro intpl sf:req, lm:req
    _cop2_op 9, \sf, 0, 0, 0, \lm, 0x11
.endm

.macro ncs sf:req, lm:req
    _cop2_op 12, \sf, 0, 0, 0, \lm, 0x1e
.endm

.macro nct sf:req, lm:req
    _cop2_op 13, \sf, 0, 0, 0, \lm, 0x20
.endm

.macro nccs sf:req, lm:req
    _cop2_op 16, \sf, 0, 0, 0, \lm, 0x1b
.endm

.macro ncct sf:req, lm:req
    _cop2_op 17, \sf, 0, 0, 0, \lm, 0x3f
.endm

.macro ncds sf:req, lm:req
    _cop2_op 14, \sf, 0, 0, 0, \lm, 0x13
.endm

.macro ncdt sf:req, lm:req
    _cop2_op 15, \sf, 0, 0, 0, \lm, 0x16
.endm

.macro cc sf:req, lm:req
    _cop2_op 19, \sf, 0, 0, 0, \lm, 0x1c
.endm

.macro cdp sf:req, lm:req
    _cop2_op 18, \sf, 0, 0, 0, \lm, 0x14
.endm

.macro sqr sf:req, lm:req
    _cop2_op 10, \sf, 0, 0, 0, \lm, 0x28
.endm

.macro gpf sf:req, lm:req
    _cop2_op 25, \sf, 0, 0, 0, \lm, 0x3d
.endm

.macro gpl sf:req, lm:req
    _cop2_op 26, \sf, 0, 0, 0, \lm, 0x3e
.endm

.macro mvmva sf:req, mx:req, v:req, cv:req, lm:req
    _cop2_op 4, \sf, \mx, \v, \cv, \lm, 0x12
.endm

.macro nclip
    _cop2_op 20, 0, 0, 0, 0, 0, 0x06
.endm

.macro avsz3
    _cop2_op 21, 1, 0, 0, 0, 0, 0x2d
.endm

.macro avsz4
    _cop2_op 22, 1, 0, 0, 0, 0, 0x2e
.endm
