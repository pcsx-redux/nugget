#include "psyqo/gte-kernels.hh"

using namespace psyqo::GTE::Kernels;

extern void next();
extern volatile int g_go;

// Each command comes last before a return, a call and a loop's branch, the
// places the assembler would otherwise move it from.
#define CHECK(name, ...)                   \
    void name##Return() { __VA_ARGS__(); } \
    void name##Call() {                    \
        __VA_ARGS__();                     \
        next();                            \
        __VA_ARGS__();                     \
        next();                            \
    }                                      \
    void name##Loop() {                    \
        while (g_go) __VA_ARGS__();        \
        do {                               \
            __VA_ARGS__();                 \
        } while (g_go);                    \
    }

CHECK(checkRtps, rtps)
CHECK(checkRtpt, rtpt)
CHECK(checkDpcs, dpcs)
CHECK(checkDpct, dpct)
CHECK(checkIntpl, intpl)
CHECK(checkSqr, sqr<Shifted>)
CHECK(checkSqr0, sqr<Unshifted>)
CHECK(checkNcs, ncs)
CHECK(checkNct, nct)
CHECK(checkNcds, ncds)
CHECK(checkNcdt, ncdt)
CHECK(checkNccs, nccs)
CHECK(checkNcct, ncct)
CHECK(checkCdp, cdp)
CHECK(checkCc, cc)
CHECK(checkNclip, nclip)
CHECK(checkAvsz3, avsz3)
CHECK(checkAvsz4, avsz4)
CHECK(checkCp, cp<Shifted>)
CHECK(checkCp0, cp<Unshifted>)
CHECK(checkGpf, gpf<Shifted>)
CHECK(checkGpf0, gpf<Unshifted>)
CHECK(checkGpl, gpl<Shifted>)
CHECK(checkGpl0, gpl<Unshifted>)
CHECK(checkMvmva, mvmva<MX::RT, MV::V0>)
CHECK(checkMvmvaIR, mvmva<MX::LC, MV::IR, TV::BK>)
