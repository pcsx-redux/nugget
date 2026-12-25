/*

MIT License

Copyright (c) 2023 PCSX-Redux authors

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

#pragma once

#include <stdint.h>

namespace psyqo {

namespace GTE {

/**
 * @brief The GTE math kernels.
 *
 * @details This namespace contains all of the PS1 GTE math kernels.
 * They are not necessarily meant to be used directly, but they are
 * still exposed publicly as they may be useful to some. Their usage
 * is delicate, as the compiler will not be able to understand the
 * interlocking nature of the GTE, and thus will not be able to add
 * the necessary hazard stalls. This means that the programmer must
 * be careful to add the necessary stalls themselves.
 *
 * In the formulas, `rt` is the rotation matrix, `tr` the translation vector,
 * `ll` the light matrix, `lc` the light color matrix, `bk` the background
 * color, and `fc` the far color. `v0` to `v2` are the input vectors, `sv` is IR1
 * to IR3, `lv` is MAC1 to MAC3, `dp` is IR0, `opz` is MAC0, `rgb` is the RGB
 * register, and `rgb0` to `rgb2`, `sxy0` to `sxy2`, and `sz0` to `sz3` are the
 * color, the screen coordinate and the depth FIFOs.
 *
 * The functions named after a matrix and a vector, such as `rtv0tr`, are all
 * `mvmva`, and take 8 cycles.
 */
namespace Kernels {

/**
 * @brief Shift factor: whether the results are shifted right by 12.
 */
enum SF : unsigned { Unshifted, Shifted };
/**
 * @brief Lower limit of IR1 to IR3: -32768, or 0 with `Limited`.
 */
enum LM : unsigned { Unlimited, Limited };

// Issues a GTE command, and keeps the assembler from moving it into the delay
// slot of a jump. An interrupt landing on a command returns past it, as it has
// already executed, but the handler cannot tell for a command in a delay slot,
// which would then execute twice.
template <uint32_t op>
static inline void issueCommand() {
#ifndef PS1_PC_PORT
    asm inline volatile(".set push\n\t.set noreorder\n\tcop2 %0\n\t.set pop" : : "i"(op));
#endif
}

// Coordinate and Perspective Transformation

/**
 * @brief RTPS - Perspective Transformation (single).
 *
 * - 15 cycles.
 * - `pers(([rt]·[v0]) >> 12 + [tr]) -> sxy2`
 */
static inline void rtps() {
#ifndef PS1_PC_PORT
    issueCommand<0x0180001>();
#endif
}

/**
 * @brief RTPT - Perspective Transformation (triple).
 *
 * - 23 cycles.
 * - `pers(([rt]·[v0]) >> 12 + [tr]) -> sxy0`
 * - `pers(([rt]·[v1]) >> 12 + [tr]) -> sxy1`
 * - `pers(([rt]·[v2]) >> 12 + [tr]) -> sxy2`
 */
static inline void rtpt() {
#ifndef PS1_PC_PORT
    issueCommand<0x0280030>();
#endif
}

// Depth Queuing

/**
 * @brief DCPL - Depth Cue Color light.
 *
 * - 8 cycles.
 * - `(1 - dp)·[rgb·sv] + dp·[fc] -> rgb2, lv, sv`
 */
static inline void dpcl() {
#ifndef PS1_PC_PORT
    issueCommand<0x0680029>();
#endif
}

/**
 * @brief DPCS - Depth Cueing (single).
 *
 * - 8 cycles.
 * - `(1 - dp)·[rgb] + dp·[fc] -> rgb2, lv, sv`
 */
static inline void dpcs() {
#ifndef PS1_PC_PORT
    issueCommand<0x0780010>();
#endif
}

/**
 * @brief DPCT - Depth Cueing (triple).
 *
 * - 17 cycles.
 * - `(1 - dp)·[rgb0] + dp·[fc] -> rgb0, lv, sv`
 * - `(1 - dp)·[rgb1] + dp·[fc] -> rgb1, lv, sv`
 * - `(1 - dp)·[rgb2] + dp·[fc] -> rgb2, lv, sv`
 */
static inline void dpct() {
#ifndef PS1_PC_PORT
    issueCommand<0x0f8002a>();
#endif
}

/**
 * @brief INTPL - Interpolation of a vector and far color.
 *
 * - 8 cycles.
 * - `(1 - dp)·[sv] + dp·[fc] -> rgb2, lv, sv`
 */
static inline void intpl() {
#ifndef PS1_PC_PORT
    issueCommand<0x0980011>();
#endif
}

/**
 * @brief Termwise Vector Square.
 *
 * - 5 cycles.
 * - `[sv.x² >> 12, sv.y² >> 12, sv.z² >> 12] -> lv, sv`
 */
template <SF sf = Shifted>
static inline void sqr() {
#ifndef PS1_PC_PORT
    if constexpr (sf == Shifted) {
        issueCommand<0x0a80428>();
    } else {
        issueCommand<0x0a00428>();
    }
#endif
}

// Light Source Calculations

/**
 * @brief NCS - Normal color (single).
 *
 * - 14 cycles.
 * - `limit(([ll]·[v0]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> rgb2`
 */
static inline void ncs() {
#ifndef PS1_PC_PORT
    issueCommand<0x0c8041e>();
#endif
}

/**
 * @brief NCT - Normal color (triple).
 *
 * - 30 cycles.
 * - `limit(([ll]·[v0]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> rgb0`
 * - `limit(([ll]·[v1]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> rgb1`
 * - `limit(([ll]·[v2]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> rgb2`
 */
static inline void nct() {
#ifndef PS1_PC_PORT
    issueCommand<0x0d80420>();
#endif
}

/**
 * @brief NCDS - Normal color depth cue (single vector).
 *
 * - 19 cycles.
 * - `limit(([ll]·[v0]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> sv`
 * - `(1 - dp)·[rgb·sv] + dp·[fc] -> rgb2`
 */
static inline void ncds() {
#ifndef PS1_PC_PORT
    issueCommand<0x0e80413>();
#endif
}

/**
 * @brief NCDT - Normal color depth cue (triple vectors).
 *
 * - 44 cycles.
 * - `limit(([ll]·[v0]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> sv`
 * - `(1 - dp)·[rgb·sv] + dp·[fc] -> rgb0`
 * - `limit(([ll]·[v1]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> sv`
 * - `(1 - dp)·[rgb·sv] + dp·[fc] -> rgb1`
 * - `limit(([ll]·[v2]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> sv`
 * - `(1 - dp)·[rgb·sv] + dp·[fc] -> rgb2`
 */
static inline void ncdt() {
#ifndef PS1_PC_PORT
    issueCommand<0x0f80416>();
#endif
}

/**
 * @brief NCCS - Normal Color Color (single vector).
 *
 * - 17 cycles.
 * - `limit(([ll]·[v0]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> sv`
 * - `[rgb·sv] -> rgb2`
 */
static inline void nccs() {
#ifndef PS1_PC_PORT
    issueCommand<0x0108041b>();
#endif
}

/**
 * @brief NCCT - Normal Color Color (triple vector).
 *
 * - 39 cycles.
 * - `limit(([ll]·[v0]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> sv`
 * - `[rgb·sv] -> rgb0`
 * - `limit(([ll]·[v1]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> sv`
 * - `[rgb·sv] -> rgb1`
 * - `limit(([ll]·[v2]) >> 12) -> sv`
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> sv`
 * - `[rgb·sv] -> rgb2`
 */
static inline void ncct() {
#ifndef PS1_PC_PORT
    issueCommand<0x0118043f>();
#endif
}

/**
 * @brief Color Depth Que.
 *
 * - 13 cycles.
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> sv`
 * - `(1 - dp)·[rgb·sv] + dp·[fc] -> rgb2`
 */
static inline void cdp() {
#ifndef PS1_PC_PORT
    issueCommand<0x01280414>();
#endif
}

/**
 * @brief Color Color.
 *
 * - 11 cycles.
 * - `limit(([lc]·[sv]) >> 12) + [bk] -> sv`
 * - `[rgb·sv] -> rgb2`
 */
static inline void cc() {
#ifndef PS1_PC_PORT
    issueCommand<0x0138041c>();
#endif
}

/**
 * @brief NCLIP - Normal clipping.
 *
 * - 8 cycles.
 * - `sx0*sy1 + sx1*sy2 + sx2*sy0 - sx0*sy2 - sx1*sy0 - sx2*sy1 -> opz`
 *
 * This is the determinant of the matrix whose rows are
 * `[sx1 - sx0, sy1 - sy0]` and `[sx2 - sx0, sy2 - sy0]`.
 */
static inline void nclip() {
#ifndef PS1_PC_PORT
    issueCommand<0x01400006>();
#endif
}

// Z Average

/**
 * @brief AVSZ3 - Average of three Z values (for Triangles).
 *
 * - 5 cycles.
 * - `zsf3 * (sz1 + sz2 + sz3) -> otz`
 */
static inline void avsz3() {
#ifndef PS1_PC_PORT
    issueCommand<0x0158002d>();
#endif
}

/**
 * @brief AVSZ4 - Average of four Z values (for Quads).
 *
 * - 6 cycles.
 * - `zsf4 * (sz0 + sz1 + sz2 + sz3) -> otz`
 */
static inline void avsz4() {
#ifndef PS1_PC_PORT
    issueCommand<0x0168002e>();
#endif
}

/**
 * @brief Cross Product (improperly named Outer Product in Sony's lingo).
 *
 * - 6 cycles.
 * - `rt.22 * ir3 - rt.33 * ir2 -> ir1`
 * - `rt.33 * ir1 - rt.11 * ir3 -> ir2`
 * - `rt.11 * ir2 - rt.22 * ir1 -> ir3`
 */
template <SF sf = Shifted>
static inline void cp() {
#ifndef PS1_PC_PORT
    if constexpr (sf == Shifted) {
        issueCommand<0x0178000c>();
    } else {
        issueCommand<0x0170000c>();
    }
#endif
}

// General Interpolation

/**
 * @brief General purpose interpolation.
 *
 * - 5 cycles.
 * - `dp·[sv] -> lv, sv`
 */
template <SF sf = Shifted>
static inline void gpf() {
#ifndef PS1_PC_PORT
    if constexpr (sf == Shifted) {
        issueCommand<0x0198003d>();
    } else {
        issueCommand<0x0190003d>();
    }
#endif
}

/**
 * @brief General purpose interpolation with base.
 *
 * - 5 cycles.
 * - `[lv] + dp·[sv] -> lv, sv`
 */
template <SF sf = Shifted>
static inline void gpl() {
#ifndef PS1_PC_PORT
    if constexpr (sf == Shifted) {
        issueCommand<0x01a8003e>();
    } else {
        issueCommand<0x01a0003e>();
    }
#endif
}

// All of the MVMVA operations take 8 cycles to complete.
// The MVMVA operation is the basis for the matrix math operations.
// The functions defined right underneath are simply aliases. They
// are provided for convenience, as programmers may know them from
// the original PS1 SDK documentation, but using the MVMVA operation
// directly may actually be more readable.

/**
 * @brief Multiplication matrix: rotation, light source direction, light source
 * color.
 */
enum class MX : unsigned { RT, LL, LC };
/**
 * @brief Multiplication vector: V0, V1, V2, or IR1 to IR3.
 */
enum class MV : unsigned { V0, V1, V2, IR };
/**
 * @brief Translation vector: translation, back color, far color, zero.
 *
 * @details The hardware does not add the far color properly: with `FC`, the
 * result is only the last two products of each row, so the same as with `Zero`
 * and an x of 0.
 */
enum class TV : unsigned { TR, BK, FC, Zero };

/**
 * @brief Multiplies a vector by a matrix, and adds a vector.
 *
 * @details This takes 8 cycles.
 * - `([mx]·[v]) >> 12 + [cv] -> lv, sv`
 *
 * @tparam mx The matrix.
 * @tparam v The vector to multiply.
 * @tparam cv The vector to add.
 * @tparam sf Whether to shift the products right by 12.
 * @tparam lm The lower limit of the result in IR1 to IR3.
 */
template <MX mx, MV v, TV cv = TV::Zero, SF sf = Shifted, LM lm = Unlimited>
void mvmva() {
#ifndef PS1_PC_PORT
    constexpr uint32_t op =
        (4 << 20) | (sf << 19) | (uint32_t(mx) << 17) | (uint32_t(v) << 15) | (uint32_t(cv) << 13) | (lm << 10) | 18;
    issueCommand<op>();
#endif
}

// Coordinate Conversion, Light Source Calculations

/** @brief `([rt]·[v0]) >> 12 + [tr] -> lv, sv` */
static inline void rt() { mvmva<MX::RT, MV::V0, TV::TR>(); }
/** @brief `limit(([ll]·[v0]) >> 12) -> lv, sv` */
static inline void ll() { mvmva<MX::LL, MV::V0, TV::Zero, SF::Shifted, LM::Limited>(); }
/** @brief `limit(([lc]·[sv]) >> 12) + [bk] -> lv, sv` */
static inline void lc() { mvmva<MX::LC, MV::IR, TV::BK, SF::Shifted, LM::Limited>(); }
/** @brief `[rt]·[sv] -> lv` */
static inline void rtir_sf0() { mvmva<MX::RT, MV::IR, TV::Zero, SF::Unshifted>(); }

// General Matrix Operations

/** @brief `([rt]·[v0]) >> 12 -> lv, sv` */
static inline void rtv0() { mvmva<MX::RT, MV::V0, TV::Zero>(); }
/** @brief `([rt]·[v1]) >> 12 -> lv, sv` */
static inline void rtv1() { mvmva<MX::RT, MV::V1, TV::Zero>(); }
/** @brief `([rt]·[v2]) >> 12 -> lv, sv` */
static inline void rtv2() { mvmva<MX::RT, MV::V2, TV::Zero>(); }
/** @brief `([rt]·[sv]) >> 12 -> lv, sv` */
static inline void rtir() { mvmva<MX::RT, MV::IR, TV::Zero>(); }
/** @brief `([rt]·[v0]) >> 12 + [tr] -> lv, sv` */
static inline void rtv0tr() { mvmva<MX::RT, MV::V0, TV::TR>(); }
/** @brief `([rt]·[v1]) >> 12 + [tr] -> lv, sv` */
static inline void rtv1tr() { mvmva<MX::RT, MV::V1, TV::TR>(); }
/** @brief `([rt]·[v2]) >> 12 + [tr] -> lv, sv` */
static inline void rtv2tr() { mvmva<MX::RT, MV::V2, TV::TR>(); }
/** @brief `([rt]·[sv]) >> 12 + [tr] -> lv, sv` */
static inline void rtirtr() { mvmva<MX::RT, MV::IR, TV::TR>(); }
/** @brief `([rt]·[v0]) >> 12 + [bk] -> lv, sv` */
static inline void rtv0bk() { mvmva<MX::RT, MV::V0, TV::BK>(); }
/** @brief `([rt]·[v1]) >> 12 + [bk] -> lv, sv` */
static inline void rtv1bk() { mvmva<MX::RT, MV::V1, TV::BK>(); }
/** @brief `([rt]·[v2]) >> 12 + [bk] -> lv, sv` */
static inline void rtv2bk() { mvmva<MX::RT, MV::V2, TV::BK>(); }
/** @brief `([rt]·[sv]) >> 12 + [bk] -> lv, sv` */
static inline void rtirbk() { mvmva<MX::RT, MV::IR, TV::BK>(); }
/** @brief `([rt]*[0, v0.y, v0.z]) >> 12 -> lv, sv`, see `TV` */
static inline void rtv0fc() { mvmva<MX::RT, MV::V0, TV::FC>(); }
/** @brief `([rt]*[0, v1.y, v1.z]) >> 12 -> lv, sv`, see `TV` */
static inline void rtv1fc() { mvmva<MX::RT, MV::V1, TV::FC>(); }
/** @brief `([rt]*[0, v2.y, v2.z]) >> 12 -> lv, sv`, see `TV` */
static inline void rtv2fc() { mvmva<MX::RT, MV::V2, TV::FC>(); }
/** @brief `([rt]*[0, sv.y, sv.z]) >> 12 -> lv, sv`, see `TV` */
static inline void rtirfc() { mvmva<MX::RT, MV::IR, TV::FC>(); }
/** @brief `([ll]·[v0]) >> 12 -> lv, sv` */
static inline void llv0() { mvmva<MX::LL, MV::V0, TV::Zero>(); }
/** @brief `([ll]·[v1]) >> 12 -> lv, sv` */
static inline void llv1() { mvmva<MX::LL, MV::V1, TV::Zero>(); }
/** @brief `([ll]·[v2]) >> 12 -> lv, sv` */
static inline void llv2() { mvmva<MX::LL, MV::V2, TV::Zero>(); }
/** @brief `([ll]·[sv]) >> 12 -> lv, sv` */
static inline void llir() { mvmva<MX::LL, MV::IR, TV::Zero>(); }
/** @brief `([ll]·[v0]) >> 12 + [tr] -> lv, sv` */
static inline void llv0tr() { mvmva<MX::LL, MV::V0, TV::TR>(); }
/** @brief `([ll]·[v1]) >> 12 + [tr] -> lv, sv` */
static inline void llv1tr() { mvmva<MX::LL, MV::V1, TV::TR>(); }
/** @brief `([ll]·[v2]) >> 12 + [tr] -> lv, sv` */
static inline void llv2tr() { mvmva<MX::LL, MV::V2, TV::TR>(); }
/** @brief `([ll]·[sv]) >> 12 + [tr] -> lv, sv` */
static inline void llirtr() { mvmva<MX::LL, MV::IR, TV::TR>(); }
/** @brief `([ll]·[v0]) >> 12 + [bk] -> lv, sv` */
static inline void llv0bk() { mvmva<MX::LL, MV::V0, TV::BK>(); }
/** @brief `([ll]·[v1]) >> 12 + [bk] -> lv, sv` */
static inline void llv1bk() { mvmva<MX::LL, MV::V1, TV::BK>(); }
/** @brief `([ll]·[v2]) >> 12 + [bk] -> lv, sv` */
static inline void llv2bk() { mvmva<MX::LL, MV::V2, TV::BK>(); }
/** @brief `([ll]·[sv]) >> 12 + [bk] -> lv, sv` */
static inline void llirbk() { mvmva<MX::LL, MV::IR, TV::BK>(); }
/** @brief `([ll]*[0, v0.y, v0.z]) >> 12 -> lv, sv`, see `TV` */
static inline void llv0fc() { mvmva<MX::LL, MV::V0, TV::FC>(); }
/** @brief `([ll]*[0, v1.y, v1.z]) >> 12 -> lv, sv`, see `TV` */
static inline void llv1fc() { mvmva<MX::LL, MV::V1, TV::FC>(); }
/** @brief `([ll]*[0, v2.y, v2.z]) >> 12 -> lv, sv`, see `TV` */
static inline void llv2fc() { mvmva<MX::LL, MV::V2, TV::FC>(); }
/** @brief `([ll]*[0, sv.y, sv.z]) >> 12 -> lv, sv`, see `TV` */
static inline void llirfc() { mvmva<MX::LL, MV::IR, TV::FC>(); }
/** @brief `([lc]·[v0]) >> 12 -> lv, sv` */
static inline void lcv0() { mvmva<MX::LC, MV::V0, TV::Zero>(); }
/** @brief `([lc]·[v1]) >> 12 -> lv, sv` */
static inline void lcv1() { mvmva<MX::LC, MV::V1, TV::Zero>(); }
/** @brief `([lc]·[v2]) >> 12 -> lv, sv` */
static inline void lcv2() { mvmva<MX::LC, MV::V2, TV::Zero>(); }
/** @brief `([lc]·[sv]) >> 12 -> lv, sv` */
static inline void lcir() { mvmva<MX::LC, MV::IR, TV::Zero>(); }
/** @brief `([lc]·[v0]) >> 12 + [tr] -> lv, sv` */
static inline void lcv0tr() { mvmva<MX::LC, MV::V0, TV::TR>(); }
/** @brief `([lc]·[v1]) >> 12 + [tr] -> lv, sv` */
static inline void lcv1tr() { mvmva<MX::LC, MV::V1, TV::TR>(); }
/** @brief `([lc]·[v2]) >> 12 + [tr] -> lv, sv` */
static inline void lcv2tr() { mvmva<MX::LC, MV::V2, TV::TR>(); }
/** @brief `([lc]·[sv]) >> 12 + [tr] -> lv, sv` */
static inline void lcirtr() { mvmva<MX::LC, MV::IR, TV::TR>(); }
/** @brief `([lc]·[v0]) >> 12 + [bk] -> lv, sv` */
static inline void lcv0bk() { mvmva<MX::LC, MV::V0, TV::BK>(); }
/** @brief `([lc]·[v1]) >> 12 + [bk] -> lv, sv` */
static inline void lcv1bk() { mvmva<MX::LC, MV::V1, TV::BK>(); }
/** @brief `([lc]·[v2]) >> 12 + [bk] -> lv, sv` */
static inline void lcv2bk() { mvmva<MX::LC, MV::V2, TV::BK>(); }
/** @brief `([lc]·[sv]) >> 12 + [bk] -> lv, sv` */
static inline void lcirbk() { mvmva<MX::LC, MV::IR, TV::BK>(); }
/** @brief `([lc]*[0, v0.y, v0.z]) >> 12 -> lv, sv`, see `TV` */
static inline void lcv0fc() { mvmva<MX::LC, MV::V0, TV::FC>(); }
/** @brief `([lc]*[0, v1.y, v1.z]) >> 12 -> lv, sv`, see `TV` */
static inline void lcv1fc() { mvmva<MX::LC, MV::V1, TV::FC>(); }
/** @brief `([lc]*[0, v2.y, v2.z]) >> 12 -> lv, sv`, see `TV` */
static inline void lcv2fc() { mvmva<MX::LC, MV::V2, TV::FC>(); }
/** @brief `([lc]*[0, sv.y, sv.z]) >> 12 -> lv, sv`, see `TV` */
static inline void lcirfc() { mvmva<MX::LC, MV::IR, TV::FC>(); }

}  // namespace Kernels

}  // namespace GTE

}  // namespace psyqo
