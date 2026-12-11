// define COOP_FREESTANDING to use coop without the standard library, see platform.hpp
#pragma once

#if defined(COOP_FREESTANDING)
#include <noxx/int.hpp>

namespace coop {
using size_t    = usize;
using uintptr_t = usize;
using uint64_t  = u64;
} // namespace coop

#if !defined(COOP_NO_FRAME_CACHE)
#define COOP_NO_FRAME_CACHE
#endif
#else
#include <cstddef>
#include <cstdint>
#endif

namespace coop {
constexpr auto time_infinite = uint64_t(-1);
} // namespace coop
