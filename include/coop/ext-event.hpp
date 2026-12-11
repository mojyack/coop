#pragma once
#include "ext-event-pre.hpp"
#include "runner.hpp"

namespace coop {
inline auto ExtEvent::notify() -> void {
    const auto r = runner;
    if(r != nullptr) {
        r->ext_notified = true;
    }
}

inline auto ExtAWaiter::await_ready() -> bool {
    if(event->waiter != nullptr) {
        result = EventResult::Error;
        return true;
    }
    return event->available();
}

template <CoHandleLike CoHandle>
inline auto ExtAWaiter::await_suspend(CoHandle caller_task) -> void {
    const auto runner = caller_task.promise().runner;
    event->runner     = runner;
    event->waiter     = runner->current_task;
    runner->ext_wait(*this, timeout);
}

inline auto ExtAWaiter::await_resume() const -> EventResult {
    if(result != EventResult::Ok) {
        return result;
    }
    return ok ? EventResult::Ok : EventResult::TimedOut;
}

inline auto wait_for_event(ExtEvent& event, const uint64_t timeout_us) -> ExtAWaiter {
    return ExtAWaiter{.event = &event, .timeout = timeout_us};
}
} // namespace coop
