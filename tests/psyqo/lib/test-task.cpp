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

#include "psyqo/task.hh"
#include "snitch_all.hpp"

using psyqo::TaskQueue;

namespace {

struct Queues {
    TaskQueue inner, first, second;
    TaskQueue::Task* waiting = nullptr;
    unsigned firstResolved = 0, firstRejected = 0, secondDone = 0;

    // Resetting the queue destroys the handler this is called from, so it lives outside.
    void restart() {
        inner.reset();
        inner.startWith([this](auto task) { waiting = task; });
        second.startWith(inner.schedule()).finally([this](auto) { secondDone++; });
        second.run();
    }
};

// A queue runs inside a first one. Its finally handler starts it again inside a second
// one, with a task that is still waiting when the handler returns.
void restartFromFinally(bool succeed) {
    Queues q;
    q.inner.startWith([succeed](auto task) { task->complete(succeed); }).finally([&q](auto) { q.restart(); });
    q.first.startWith(q.inner.schedule())
        .then([&q](auto task) {
            q.firstResolved++;
            task->resolve();
        })
        .butCatch([&q](auto) { q.firstRejected++; });
    q.first.run();

    CHECK(q.firstResolved == (succeed ? 1 : 0));
    CHECK(q.firstRejected == (succeed ? 0 : 1));
    CHECK(q.secondDone == 0);
    REQUIRE(q.waiting != nullptr);
    q.waiting->resolve();
    CHECK(q.secondDone == 1);
}

}  // namespace

TEST_CASE("TaskQueue: a finally handler can run its queue again after a success", "[task]") {
    restartFromFinally(true);
}

TEST_CASE("TaskQueue: a finally handler can run its queue again after a failure", "[task]") {
    restartFromFinally(false);
}
