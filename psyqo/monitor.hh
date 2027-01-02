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

#pragma once

namespace psyqo {

/**
 * @brief A debug monitor inside the program.
 *
 * @details `Kernel::takeOverKernel` removes the kernel that a resident debug
 * monitor hooks into, and with it the file access, the console text and the
 * crash reports that the monitor's host gives to a program. This is a small
 * monitor that is part of the program, and that talks to the same host tool,
 * psxmon, with the same protocol (monitor/PROTOCOL.md). In `main`:
 *
 * @code
 * psyqo::installSIO1Driver();
 * psyqo::Monitor::install();
 * psyqo::Monitor::registerCrashReport();
 * psyqo::Monitor::registerStop();
 * psyqo::Monitor::registerVRAMCapture();
 * psyqo::Kernel::takeOverKernel();
 * return app.run();
 * @endcode
 *
 * These functions can be called in any order, once each, before handing over
 * control to the application. The link driver, `installSIO1Driver` here, is
 * needed by all the others, which stop the program without it, and has to be
 * for the wire the host is on. The cost of each function will only be added to
 * the binary if it is called. If the kernel is not taken over, they do nothing:
 * the resident monitor still does its work.
 *
 * While the host is served, interrupts are off, so VBlanks are missed. With
 * no host to answer, a file access, an exit or a crash waits forever; console
 * text does not. Breakpoints are not available: the monitor refuses them.
 *
 * The first 64kB of memory are where the kernel and a resident monitor are.
 * A program that a resident monitor loads there overwrites the monitor while
 * it is loading. Use the default address, or a packed binary.
 */
namespace Monitor {

/**
 * @brief Serves PCDRV file access, console text and the exit code.
 *
 * @details The functions of common/kernel/pcdrv.h work as they do under a
 * resident monitor, including `PCexit`, except for `PCprobe`, which needs the
 * retail kernel. They can't be called from an interrupt handler: the program
 * stops there. The text of `ramsyscall_printf`, `syscall_write` and
 * `syscall_puts` is sent to the host, without its zero bytes. When the host
 * stops reading, text is dropped after about a tenth of a second.
 *
 * This uses the break categories 0 and 4 of `Kernel::setBreakHandler`.
 */
void install();

/**
 * @brief Reports crashes to the host.
 *
 * @details An unhandled exception, including a break without a handler,
 * stops the program and tells the host, which can then read the registers
 * and the memory. So does `Kernel::abort`, and a failed `Kernel::assert`,
 * after its message; without this call they only print, and the host waits
 * for a program that no longer does anything. The program can't be resumed. If
 * `Kernel::installCrashHandler` is also used, its screen is drawn first, and
 * stays on display.
 */
void registerCrashReport();

/**
 * @brief Lets the host stop the program between two frames.
 *
 * @details The link is looked at once per frame, before `Scene::frame` is
 * called. When the host asked for it, the program stops there until the
 * host resumes it. A request that comes while a file access is served is
 * kept for the next frame. This uses the break 14, 0x30b, in the category of
 * `Kernel::queuePsyqoBreakHandler`.
 */
void registerStop();

/**
 * @brief Lets the host read the VRAM while it has the program stopped.
 *
 * @details With `registerStop`, the host can take a picture of the running
 * program at any time: the stop comes between two frames, and the frame on
 * display is complete. It also works after a crash, with
 * `registerCrashReport`. The application must not send anything to the GPU on
 * its own from an interrupt handler.
 */
void registerVRAMCapture();

}  // namespace Monitor

}  // namespace psyqo
