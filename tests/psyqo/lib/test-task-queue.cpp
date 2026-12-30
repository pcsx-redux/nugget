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

#include <EASTL/type_traits.h>

#include "psyqo/task.hh"
#include "snitch_all.hpp"

using psyqo::TaskQueue;

namespace {

struct Calls {
    TaskQueue queue;
    unsigned caught = 0;
    unsigned finished = 0;
    unsigned finishedAgain = 0;
    bool ordered = true;

    void restart() {
        queue.startWith([](auto task) { task->reject(); }).butCatch([this](auto) { caught++; }).finally([this](auto) {
            finishedAgain++;
        });
        queue.run();
    }

    void setUpAgain() {
        queue.startWith([](auto task) { task->resolve(); }).finally([this](auto) { finishedAgain++; });
    }
};

}  // namespace

TEST_CASE("TaskQueue: catch and finally are both called in every failed run", "[task-queue]") {
    Calls c;
    c.queue.startWith([](auto task) { task->reject(); })
        .butCatch([&c](auto) {
            c.ordered = c.ordered && (c.caught == c.finished);
            c.caught++;
        })
        .finally([&c](auto) { c.finished++; });
    c.queue.run();
    CHECK(c.caught == 1);
    CHECK(c.finished == 1);
    c.queue.run();
    CHECK(c.caught == 2);
    CHECK(c.finished == 2);
    CHECK(c.ordered);
}

TEST_CASE("TaskQueue: finally is called when a run succeeds after a failed one", "[task-queue]") {
    Calls c;
    bool succeed = false;
    c.queue.startWith([&succeed](auto task) { task->complete(succeed); })
        .butCatch([&c](auto) { c.caught++; })
        .finally([&c](auto) { c.finished++; });
    c.queue.run();
    succeed = true;
    c.queue.run();
    CHECK(c.caught == 1);
    CHECK(c.finished == 2);
}

// A handler can give the queue new tasks and handlers. The run that failed still ends
// with the finally handler it had, and the queue keeps the new one.
TEST_CASE("TaskQueue: a catch handler can set the queue up again", "[task-queue]") {
    Calls c;
    c.queue.startWith([](auto task) { task->reject(); })
        .butCatch([&c](auto) {
            c.caught++;
            c.setUpAgain();
        })
        .finally([&c](auto) { c.finished++; });
    c.queue.run();
    CHECK(c.caught == 1);
    CHECK(c.finished == 1);
    CHECK(c.finishedAgain == 0);
    c.queue.run();
    CHECK(c.finished == 1);
    CHECK(c.finishedAgain == 1);
}

TEST_CASE("TaskQueue: a finally handler can set the queue up again", "[task-queue]") {
    Calls c;
    c.queue.startWith([](auto task) { task->reject(); }).butCatch([&c](auto) { c.caught++; }).finally([&c](auto) {
        c.finished++;
        c.restart();
    });
    c.queue.run();
    CHECK(c.caught == 2);
    CHECK(c.finished == 1);
    CHECK(c.finishedAgain == 1);
    c.queue.run();
    CHECK(c.caught == 3);
    CHECK(c.finished == 1);
    CHECK(c.finishedAgain == 2);
}

TEST_CASE("TaskQueue: a catch handler can run the queue again, and each run has its finally", "[task-queue]") {
    Calls c;
    c.queue.startWith([&c](auto task) { task->complete(c.caught > 0); })
        .butCatch([&c](auto queue) {
            c.caught++;
            queue->run();
        })
        .finally([&c](auto) { c.finished++; });
    c.queue.run();
    CHECK(c.caught == 1);
    CHECK(c.finished == 2);
}

TEST_CASE("TaskQueue: a finally handler set by the catch handler waits for its own run", "[task-queue-catch]") {
    Calls c;
    static TaskQueue::Task* s_held;
    c.queue.startWith([](auto task) { task->reject(); }).butCatch([&c](auto queue) {
        c.caught++;
        queue->startWith([](auto task) { s_held = task; }).finally([&c](auto) { c.finishedAgain++; });
        queue->run();
    });
    c.queue.run();
    CHECK(c.caught == 1);
    CHECK(c.finishedAgain == 0);
    s_held->resolve();
    CHECK(c.finishedAgain == 1);
}

// --- Moving ---

static_assert(!eastl::is_copy_constructible_v<TaskQueue>);
static_assert(!eastl::is_copy_assignable_v<TaskQueue>);

TEST_CASE("TaskQueue: a moved queue runs all of its tasks", "[task-queue-move]") {
    static TaskQueue::Task* s_held;
    static unsigned s_second, s_finished;
    static TaskQueue* s_queue;
    auto setUp = [](TaskQueue& queue) {
        s_second = s_finished = 0;
        queue.startWith([](auto task) { s_held = task; })
            .then([](auto task) {
                s_second++;
                task->resolve();
            })
            .finally([](auto queue) {
                s_finished++;
                s_queue = queue;
            });
    };
    auto check = [](TaskQueue& queue) {
        queue.run();
        s_held->resolve();
        CHECK(s_second == 1u);
        CHECK(s_finished == 1u);
        CHECK(s_queue == &queue);
        CHECK(!queue.isRunning());
    };
    TaskQueue first;
    setUp(first);
    TaskQueue second = eastl::move(first);
    check(second);
    setUp(second);
    first = eastl::move(second);
    check(first);
}
