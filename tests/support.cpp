#include <memory.h>
#include <stdio.h>
#include <stdlib.h>

#include "../include/coop/platform.hpp"
#include "noxx/int.hpp"
#include "platform.hpp"

namespace noxx {
auto console_out(const char* ptr) -> bool {
    printf("%s", ptr);
    return true;
}

auto memcpy(void* dest, const void* src, usize size) -> void {
    ::memcpy(dest, src, size);
}

auto memset(void* a, u8 c, usize size) -> void {
    ::memset(a, c, size);
}

auto memcmp(const void* a, const void* b, usize size) -> int {
    return ::memcmp(a, b, size);
}

auto strlen(const char* const str) -> usize {
    return ::strlen(str);
}
} // namespace noxx

namespace {
struct Slot {
    coop::uint64_t  time;
    test::Interrupt callback = nullptr;
    void*           data;
};

auto current_time = coop::uint64_t(0);
auto idles        = coop::size_t(0);
Slot slots[16];

auto fire_due() -> void {
    for(auto& slot : slots) {
        if(slot.callback != nullptr && slot.time <= current_time) {
            const auto callback = slot.callback;
            slot.callback       = nullptr;
            callback(slot.data);
        }
    }
}

auto next_interrupt() -> coop::uint64_t {
    auto next = coop::time_infinite;
    for(const auto& slot : slots) {
        if(slot.callback != nullptr && slot.time < next) {
            next = slot.time;
        }
    }
    return next;
}
} // namespace

namespace test {
auto schedule_interrupt(const coop::uint64_t time, const Interrupt callback, void* const data) -> void {
    for(auto& slot : slots) {
        if(slot.callback == nullptr) {
            slot = {time, callback, data};
            return;
        }
    }
    printf("too many interrupts\n");
    abort();
}

auto now() -> coop::uint64_t {
    return current_time;
}

auto idle_count() -> coop::size_t {
    return idles;
}
} // namespace test

namespace coop {
auto now_us() -> uint64_t {
    current_time += 1;
    fire_due();
    return current_time;
}

auto idle(const uint64_t deadline) -> void {
    idles += 1;
    const auto next = next_interrupt();
    const auto wake = next < deadline ? next : deadline;
    if(wake == time_infinite) {
        printf("idle forever, nothing can wake the runner\n");
        abort();
    }
    if(wake > current_time) {
        current_time = wake;
    }
    fire_due();
}
} // namespace coop
