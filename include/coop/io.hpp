#pragma once
#include "io-pre.hpp"
#include "runner.hpp"

namespace coop {
inline auto IOAWaiter::await_ready() const -> bool {
    return false;
}

template <CoHandleLike CoHandle>
inline auto IOAWaiter::await_suspend(CoHandle caller_task) -> void {
    runner = caller_task.promise().runner;
    runner->ext_wait(*this, timeout);
}

inline auto IOAWaiter::await_resume() const -> IOWaitResult {
    if(!ok) {
        return IOWaitResult{.read = false, .write = false, .error = false, .timed_out = true};
    }
    return result;
}

inline IOAWaiter::IOAWaiter(const IOHandle file, const bool read, const bool write, const uint64_t timeout_us)
    : file(file),
      read(read),
      write(write),
      timeout(timeout_us) {}
} // namespace coop
