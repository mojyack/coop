#pragma once
#include "cohandle.hpp"
#include "impl/base.hpp"

#if !defined(COOP_FREESTANDING)
#include <chrono>
#endif

namespace coop {
struct [[nodiscard]] TimeAwaiter {
    uint64_t duration; // microseconds

    auto await_ready() const -> bool;
    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) const -> void;
    auto await_resume() const -> void;
};

constexpr auto sleep_us(const uint64_t us) -> TimeAwaiter {
    return TimeAwaiter{us};
}

constexpr auto sleep_ms(const uint64_t ms) -> TimeAwaiter {
    return TimeAwaiter{ms * 1000};
}

#if !defined(COOP_FREESTANDING)
template <class Rep, class Period>
constexpr auto sleep(const std::chrono::duration<Rep, Period> duration) -> TimeAwaiter {
    const auto us = std::chrono::ceil<std::chrono::microseconds>(duration).count();
    return TimeAwaiter{us <= 0 ? 0 : uint64_t(us)};
}
#endif
} // namespace coop
