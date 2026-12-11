// virtual clock (+1us per now_us(), jumps in idle()) and emulated interrupts
#pragma once
#include "../include/coop/impl/base.hpp"

namespace test {
using Interrupt = void (*)(void* data);

auto schedule_interrupt(coop::uint64_t time, Interrupt callback, void* data) -> void;
auto now() -> coop::uint64_t;
auto idle_count() -> coop::size_t;
} // namespace test
