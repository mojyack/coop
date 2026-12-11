// implemented by the user in freestanding mode
#pragma once
#include "impl/base.hpp"

#if defined(COOP_FREESTANDING)
namespace coop {
auto now_us() -> uint64_t;
// wait until the deadline or an interrupt. may return early.
// must not miss interrupts raised just before the call, e.g. use wfe instead of wfi
auto idle(uint64_t deadline) -> void;

namespace impl {
inline auto now_us() -> uint64_t {
    return ::coop::now_us();
}
} // namespace impl
} // namespace coop
#else
#include <chrono>

namespace coop::impl {
inline auto now_us() -> uint64_t {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
} // namespace coop::impl
#endif
