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

#include <stdint.h>

#include <coroutine>

namespace psyqo {

/**
 * @brief A coroutine that is waiting for a callback.
 *
 * @details An awaiter lives in its coroutine, which can be destroyed before the callback
 * it is waiting for runs. This is a member of the awaiter, and tells the callback whether
 * there still is one: `suspend` returns a number for the callback to keep, and the
 * callback calls `isWaiting` with it before it touches the awaiter, then `resume`. All of
 * this is for the main loop only, not for interrupt handlers.
 */
class SuspendedCoroutine {
  public:
    SuspendedCoroutine() = default;
    SuspendedCoroutine(const SuspendedCoroutine&) {}
    SuspendedCoroutine& operator=(const SuspendedCoroutine&) { return *this; }
    ~SuspendedCoroutine() { unlink(); }

    [[nodiscard]] uint32_t suspend(std::coroutine_handle<> handle) {
        m_handle = handle;
        m_next = s_first;
        s_first = this;
        return m_id = ++s_lastId;
    }

    [[nodiscard]] static bool isWaiting(uint32_t id) {
        for (auto waiting = s_first; waiting; waiting = waiting->m_next) {
            if (waiting->m_id == id) return true;
        }
        return false;
    }

    /**
     * @brief Resumes the coroutine, which can destroy the awaiter.
     */
    void resume() {
        unlink();
        m_handle.resume();
    }

  private:
    void unlink() {
        for (auto link = &s_first; *link; link = &(*link)->m_next) {
            if (*link != this) continue;
            *link = m_next;
            return;
        }
    }

    static inline SuspendedCoroutine* s_first = nullptr;
    static inline uint32_t s_lastId = 0;

    std::coroutine_handle<> m_handle;
    SuspendedCoroutine* m_next = nullptr;
    uint32_t m_id = 0;
};

}  // namespace psyqo
