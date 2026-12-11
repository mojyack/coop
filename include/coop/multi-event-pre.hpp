#pragma once
#include "cohandle.hpp"
#include "impl/base.hpp"

namespace coop {
struct Task;
struct Runner;

template <class T>
struct Promise;

struct [[nodiscard]] MultiEvent {
    Runner* runner       = nullptr;
    Task*   waiters_head = nullptr;
    Task*   waiters_tail = nullptr;

    auto await_ready() const -> bool { return false; }
    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) -> void;
    auto await_resume() const -> void {}

    auto has_waiters() const -> bool { return waiters_head != nullptr; }
    // all if n == 0
    auto notify(size_t n = 0) -> void;
};

struct [[nodiscard]] MultiEventAwaiter {
    MultiEvent* event;
    uint64_t    timeout;
    bool        ok = true;

    auto await_ready() const -> bool { return false; }
    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) -> void;
    // false on timeout
    auto await_resume() const -> bool;
};

auto wait_for_event(MultiEvent& event, uint64_t timeout_us = time_infinite) -> MultiEventAwaiter;
} // namespace coop
