#pragma once
#include "cohandle.hpp"
#include "impl/base.hpp"

#if !defined(COOP_FREESTANDING)
#error "ExtEvent is only available in freestanding mode, use wait_for_file in hosted mode"
#endif

namespace coop {
struct Runner;
struct Task;

enum class EventResult : unsigned char {
    Ok,
    Error, // another task is waiting
    TimedOut,
};

struct ExtEvent {
    Runner* runner = nullptr;
    Task*   waiter = nullptr;

    // safe to call from interrupt handlers
    auto notify() -> void;

    virtual auto available() const -> bool = 0;
};

struct [[nodiscard]] ExtAWaiter {
    ExtEvent*   event;
    uint64_t    timeout;
    bool        ok     = true;
    EventResult result = EventResult::Ok;

    auto await_ready() -> bool;
    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) -> void;
    auto await_resume() const -> EventResult;
};

auto wait_for_event(ExtEvent& event, uint64_t timeout_us = time_infinite) -> ExtAWaiter;
} // namespace coop
