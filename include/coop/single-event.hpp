#pragma once
#include "impl/utility.hpp"
#include "runner.hpp"
#include "single-event-pre.hpp"

namespace coop {
inline auto SingleEvent::await_ready() -> bool {
    return impl::exchange(waiter, nullptr) == (Task*)notified;
}

template <CoHandleLike CoHandle>
inline auto SingleEvent::await_suspend(CoHandle caller_task) -> void {
    runner = caller_task.promise().runner;
    runner->event_wait(*this, nullptr, time_infinite);
}

inline auto SingleEvent::notify() -> void {
    if(waiter != nullptr && waiter != (Task*)notified) {
        runner->event_notify(*this);
    } else {
        waiter = (Task*)notified;
    }
}

inline auto SingleEventAwaiter::await_ready() -> bool {
    return event->await_ready();
}

template <CoHandleLike CoHandle>
inline auto SingleEventAwaiter::await_suspend(CoHandle caller_task) -> void {
    event->runner = caller_task.promise().runner;
    event->runner->event_wait(*event, &ok, timeout);
}

inline auto SingleEventAwaiter::await_resume() const -> bool {
    return ok;
}

inline auto wait_for_event(SingleEvent& event, const uint64_t timeout_us) -> SingleEventAwaiter {
    return SingleEventAwaiter{.event = &event, .timeout = timeout_us};
}
} // namespace coop
