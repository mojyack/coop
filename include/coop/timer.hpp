#pragma once
#include "runner.hpp"
#include "timer-pre.hpp"

namespace coop {
inline auto TimeAwaiter::await_ready() const -> bool {
    return false;
}

template <CoHandleLike CoHandle>
inline auto TimeAwaiter::await_suspend(CoHandle caller_task) const -> void {
    caller_task.promise().runner->delay(duration);
}

inline auto TimeAwaiter::await_resume() const -> void {
}
} // namespace coop
