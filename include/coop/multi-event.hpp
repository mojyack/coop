#pragma once
#include "multi-event-pre.hpp"
#include "runner.hpp"

namespace coop {
template <CoHandleLike CoHandle>
inline auto MultiEvent::await_suspend(CoHandle caller_task) -> void {
    runner = caller_task.promise().runner;
    runner->event_wait(*this, nullptr, time_infinite);
}

inline auto MultiEvent::notify(const size_t n) -> void {
    if(runner != nullptr) {
        runner->event_notify(*this, n);
    }
}

template <CoHandleLike CoHandle>
inline auto MultiEventAwaiter::await_suspend(CoHandle caller_task) -> void {
    event->runner = caller_task.promise().runner;
    event->runner->event_wait(*event, &ok, timeout);
}

inline auto MultiEventAwaiter::await_resume() const -> bool {
    return ok;
}

inline auto wait_for_event(MultiEvent& event, const uint64_t timeout_us) -> MultiEventAwaiter {
    return MultiEventAwaiter{.event = &event, .timeout = timeout_us};
}
} // namespace coop
