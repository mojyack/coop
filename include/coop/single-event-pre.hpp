#pragma once
#include "cohandle.hpp"
#include "impl/base.hpp"

namespace coop {
struct Task;
struct Runner;

template <class T>
struct Promise;

struct [[nodiscard]] SingleEvent {
    constexpr static auto notified = uintptr_t(-1);

    Runner* runner = nullptr;
    Task*   waiter = nullptr;

    auto await_ready() -> bool;
    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) -> void;
    auto await_resume() const -> void {}

    auto notify() -> void;
};

struct [[nodiscard]] SingleEventAwaiter {
    SingleEvent* event;
    uint64_t     timeout;
    bool         ok = true;

    auto await_ready() -> bool;
    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) -> void;
    // false on timeout
    auto await_resume() const -> bool;
};

auto wait_for_event(SingleEvent& event, uint64_t timeout_us = time_infinite) -> SingleEventAwaiter;
} // namespace coop
