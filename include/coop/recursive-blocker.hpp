#pragma once
#include "blocker.hpp"
#include "recursive-blocker-pre.hpp"

namespace coop {
inline auto RecursiveBlocker::block() -> void {
    if(state.fetch_add(count_unit) < count_unit) {
        // first one, block the runner
        Blocker::block();
        state.fetch_or(blocked_bit);
        state.notify_all();
    } else {
        // wait until the first one actually blocks the runner
        for(auto s = state.load(); (s & blocked_bit) == 0; s = state.load()) {
            state.wait(s);
        }
    }
    mutex.lock();
}

inline auto RecursiveBlocker::unblock() -> void {
    mutex.unlock();
    // the last one clears the blocked bit together with the count,
    // so that a thread entering after it never sees the stale bit
    auto s = state.load();
    while(true) {
        const auto last = s < count_unit * 2;
        if(state.compare_exchange_weak(s, last ? 0 : s - count_unit)) {
            if(last) {
                Blocker::unblock();
            }
            return;
        }
    }
}
} // namespace coop
