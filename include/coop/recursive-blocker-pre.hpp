#pragma once
#include <atomic>
#include <mutex>

#include "blocker-pre.hpp"

namespace coop {
// blocker which can be used from multiple threads
// the runner is kept blocked while any thread is blocking it
struct RecursiveBlocker : Blocker {
    // bit 0: runner is blocked, other bits: number of threads in block()..unblock()
    constexpr static auto blocked_bit = size_t(1);
    constexpr static auto count_unit  = size_t(2);

    std::atomic_size_t state;
    std::mutex         mutex;

    auto block() -> void;
    auto unblock() -> void;
};
} // namespace coop
