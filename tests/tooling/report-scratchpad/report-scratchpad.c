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

// The emulator reads a report chunk from the scratchpad too, within its first
// 1KB. This test hands it every chunk of its junitxml report from there, each
// one ending on the last byte accepted, so a run with PCSX_TEST_REPORT_DIR set
// only has a report to parse if that path works. The tests below check the
// edge itself: a chunk crossing the end of the first 1KB is refused.

#include <stdint.h>

#define STAGE_END 0x1f800400

#include "common/hardware/pcsxcmd.h"
#include "common/hardware/pcsxhw.h"

#undef unix
#define CESTER_NO_SIGNAL
#define CESTER_NO_TIME
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#include "exotic/cester.h"

// clang-format off

CESTER_BODY(
// Replaces the runtime's, which passes the chunk where it lies, in RAM. The
// chunks name the scratchpad through each of its three segments in turn.
void tests_reportWrite(const char *str, int size) {
    static const uint32_t segments[3] = {0x00000000, 0x80000000, 0xa0000000};
    static unsigned chunk;
    while (size > 0) {
        int n = size < 0x100 ? size : 0x100;
        char *stage = (char *)(STAGE_END - n);
        for (int i = 0; i < n; i++) stage[i] = str[i];
        pcsx_reportWrite((const void *)((uint32_t)stage | segments[chunk++ % 3]), n);
        str += n;
        size -= n;
    }
}

static uint32_t reportStatus(uint32_t data, uint32_t length, uint32_t *collecting) {
    struct pcsx_ReportWrite cmd;
    pcsx_commandInit(&cmd.header, PCSX_CMD_REPORT_WRITE, sizeof(cmd));
    cmd.data = data;
    cmd.length = length;
    cmd.collecting = 0xffffffff;
    pcsx_command(&cmd);
    *collecting = cmd.collecting;
    return cmd.header.results.status;
}
)

CESTER_TEST(scratchpad_edge, test_instance,
    uint32_t collecting, status;
    char *top = (char *)0x1f8003f8;
    if (!pcsx_present() || !pcsx_commandSupported(PCSX_CMD_REPORT_WRITE)) return;

    // Bytes that would break the report if they ever got into it. Only the
    // first 8 are in the scratchpad: a store to 1F800400h is a bus error.
    for (int i = 0; i < 8; i++) top[i] = '<';
    status = reportStatus(0x1f8003f8, 0, &collecting);
    cester_assert_uint_eq(PCSX_CMDSTATUS_OK, status);
    if (!collecting) return;
    status = reportStatus(0x1f8003f8, 9, &collecting);
    cester_assert_uint_eq(PCSX_CMDSTATUS_UNMAPPED, status);
    status = reportStatus(0x1f800400, 1, &collecting);
    cester_assert_uint_eq(PCSX_CMDSTATUS_UNMAPPED, status);
)
