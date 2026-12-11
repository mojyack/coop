#include <stdio.h>

#include "../include/coop/exit-hook.hpp"
#include "../include/coop/ext-event.hpp"
#include "../include/coop/generator.hpp"
#include "../include/coop/lock-guard.hpp"
#include "../include/coop/multi-event.hpp"
#include "../include/coop/mutex.hpp"
#include "../include/coop/promise.hpp"
#include "../include/coop/runner.hpp"
#include "../include/coop/select.hpp"
#include "../include/coop/single-event.hpp"
#include "../include/coop/task-handle.hpp"
#include "../include/coop/timer.hpp"
#include "noxx/malloc.hpp"
#include "platform.hpp"

using coop::size_t;
using coop::uint64_t;

namespace {
auto errors = size_t(0);

#define check(cond)                                               \
    if(!(cond)) {                                                 \
        printf("check failed at line %d: %s\n", __LINE__, #cond); \
        errors += 1;                                              \
    }

auto delay_task(const uint64_t ms) -> coop::Async<void> {
    co_await coop::sleep_ms(ms);
}

// device which an interrupt makes ready
struct Device : coop::ExtEvent {
    bool ready = false;

    auto available() const -> bool override {
        return ready;
    }

    static auto raise(void* const data) -> void {
        auto& self = *(Device*)data;
        self.ready = true;
        self.notify();
    }
};

auto single_event_test() -> void {
    auto runner = coop::Runner();
    auto event  = coop::SingleEvent();
    auto got    = 0;

    check(runner.push_task([](coop::SingleEvent& event, int& got) -> coop::Async<void> {
        co_await event;
        got = 1;
    }(event, got)));
    check(runner.push_task([](coop::SingleEvent& event) -> coop::Async<void> {
        co_await coop::sleep_ms(1);
        event.notify();
    }(event)));

    check(runner.run());
    check(got == 1);
}

// notify() before anyone awaits must still wake a later awaiter
auto single_event_prenotify_test() -> void {
    auto runner = coop::Runner();
    auto event  = coop::SingleEvent();
    auto got    = 0;

    event.notify();
    check(runner.push_task([](coop::SingleEvent& event, int& got) -> coop::Async<void> {
        co_await event;
        got = 1;
    }(event, got)));

    check(runner.run());
    check(got == 1);
}

auto single_event_timeout_test() -> void {
    auto runner = coop::Runner();
    auto event  = coop::SingleEvent();
    auto result = 0;

    check(runner.push_task([](coop::SingleEvent& event, int& result) -> coop::Async<void> {
        const auto begin = test::now();
        // times out
        if(co_await coop::wait_for_event(event, 1000)) {
            co_return;
        }
        if(test::now() < begin + 1000 || event.waiter != nullptr) {
            co_return;
        }
        result += 1;
        // notified before the timeout
        if(!co_await coop::wait_for_event(event, 1000)) {
            co_return;
        }
        result += 1;
    }(event, result)));
    check(runner.push_task([](coop::SingleEvent& event) -> coop::Async<void> {
        co_await coop::sleep_us(1500);
        event.notify();
    }(event)));

    check(runner.run());
    check(result == 2);
}

auto mutex_test() -> void {
    auto runner  = coop::Runner();
    auto mutex   = coop::Mutex();
    auto counter = 0;

    const auto worker = [](coop::Mutex& mutex, int& counter) -> coop::Async<void> {
        auto       guard = co_await coop::LockGuard::lock(mutex);
        const auto seen  = counter;
        co_await coop::sleep_ms(1);
        counter = seen + 1;
    };
    check(runner.push_task(worker(mutex, counter)));
    check(runner.push_task(worker(mutex, counter)));
    check(runner.push_task(worker(mutex, counter)));

    check(runner.run());
    check(counter == 3);
}

auto multi_event_test() -> void {
    auto runner = coop::Runner();
    auto event  = coop::MultiEvent();
    auto woken  = 0;

    const auto waiter = [](coop::MultiEvent& event, int& woken) -> coop::Async<void> {
        co_await event;
        woken += 1;
    };
    check(runner.push_task(waiter(event, woken)));
    check(runner.push_task(waiter(event, woken)));
    check(runner.push_task(waiter(event, woken)));
    check(runner.push_task([](coop::MultiEvent& event) -> coop::Async<void> {
        co_await coop::sleep_ms(1);
        event.notify();
    }(event)));

    check(runner.run());
    check(woken == 3);
}

auto multi_event_timeout_test() -> void {
    auto runner = coop::Runner();
    auto event  = coop::MultiEvent();
    auto ok     = 0;
    auto failed = 0;

    const auto waiter = [](coop::MultiEvent& event, const uint64_t timeout, int& ok, int& failed) -> coop::Async<void> {
        (co_await coop::wait_for_event(event, timeout) ? ok : failed) += 1;
    };
    check(runner.push_task(waiter(event, 1000, ok, failed)));
    check(runner.push_task(waiter(event, 3000, ok, failed)));
    check(runner.push_task(waiter(event, coop::time_infinite, ok, failed)));
    check(runner.push_task([](coop::MultiEvent& event) -> coop::Async<void> {
        co_await coop::sleep_us(2000);
        event.notify();
    }(event)));

    check(runner.run());
    check(ok == 2 && failed == 1);
}

auto select_test() -> void {
    auto runner = coop::Runner();
    auto winner = size_t(999);

    check(runner.push_task([](size_t& winner) -> coop::Async<void> {
        winner = co_await coop::select(delay_task(50), delay_task(1), delay_task(80));
    }(winner)));

    check(runner.run());
    check(winner == 1);
}

auto timer_order_test() -> void {
    auto runner = coop::Runner();
    auto order  = 0;
    auto result = 0;

    const auto sleeper = [](const uint64_t us, const int expected, int& order, int& result) -> coop::Async<void> {
        co_await coop::sleep_us(us);
        if(order == expected) {
            result += 1;
        }
        order += 1;
    };
    check(runner.push_task(sleeper(300, 3, order, result)));
    check(runner.push_task(sleeper(100, 0, order, result)));
    check(runner.push_task(sleeper(200, 2, order, result)));
    check(runner.push_task(sleeper(100, 1, order, result))); // same deadline as the second, fifo
    check(runner.run());
    check(result == 4);
}

auto ext_event_test() -> void {
    auto runner = coop::Runner();
    auto device = Device();
    auto result = coop::EventResult::Error;
    auto woken  = uint64_t(0);

    test::schedule_interrupt(test::now() + 5000, Device::raise, &device);
    check(runner.push_task([](Device& device, coop::EventResult& result, uint64_t& woken) -> coop::Async<void> {
        result = co_await coop::wait_for_event(device);
        woken  = test::now();
    }(device, result, woken)));

    const auto idles = test::idle_count();
    check(runner.run());
    check(result == coop::EventResult::Ok);
    check(woken >= 5000);
    check(test::idle_count() > idles);
    check(device.waiter == nullptr);

    // already available, no suspension
    check(runner.push_task([](Device& device, coop::EventResult& result) -> coop::Async<void> {
        result = co_await coop::wait_for_event(device, 0);
    }(device, result)));
    result = coop::EventResult::Error;
    check(runner.run());
    check(result == coop::EventResult::Ok);
}

auto ext_event_timeout_test() -> void {
    auto runner = coop::Runner();
    auto device = Device();
    auto result = coop::EventResult::Ok;

    check(runner.push_task([](Device& device, coop::EventResult& result) -> coop::Async<void> {
        result = co_await coop::wait_for_event(device, 1000);
    }(device, result)));
    check(runner.run());
    check(result == coop::EventResult::TimedOut);
    check(device.waiter == nullptr);
}

auto ext_event_busy_test() -> void {
    // a task that never sleeps must not prevent ext events from being processed
    auto runner = coop::Runner();
    auto device = Device();
    auto done   = false;

    test::schedule_interrupt(test::now() + 1000, Device::raise, &device);
    check(runner.push_task([](bool& done) -> coop::Async<void> {
        while(!done) {
            coop::now_us(); // let the virtual time pass, so that the interrupt fires
            co_await coop::yield();
        }
    }(done)));
    check(runner.push_task([](Device& device, bool& done) -> coop::Async<void> {
        check(co_await coop::wait_for_event(device) == coop::EventResult::Ok);
        done = true;
    }(device, done)));
    check(runner.run());
    check(done);
}

auto ext_event_conflict_test() -> void {
    // second waiter gets an error, cancelling the first one releases the event
    auto runner = coop::Runner();
    auto device = Device();
    auto handle = coop::TaskHandle();
    auto result = coop::EventResult::Ok;

    check(runner.push_task([](Device& device) -> coop::Async<void> {
        co_await coop::wait_for_event(device);
    }(device),
                           &handle));
    check(runner.push_task([](Device& device, coop::TaskHandle& handle, coop::EventResult& result) -> coop::Async<void> {
        result = co_await coop::wait_for_event(device);
        handle.cancel();
        if(device.waiter != nullptr) {
            result = coop::EventResult::Ok;
        }
    }(device, handle, result)));
    check(runner.run());
    check(result == coop::EventResult::Error);
}

auto deadlock_test() -> void {
    auto runner = coop::Runner();
    auto event  = coop::SingleEvent();
    auto handle = coop::TaskHandle();

    check(runner.push_task([](coop::SingleEvent& event) -> coop::Async<void> {
        co_await event;
    }(event),
                           &handle));
    check(!runner.run());
    handle.cancel();
    check(event.waiter == nullptr);
    check(runner.run());
}

auto exit_hook_test() -> void {
    auto runner = coop::Runner();
    auto handle = coop::TaskHandle();
    auto log    = 0;

    check(runner.push_task([](int& log) -> coop::Async<void> {
        check(co_await coop::on_exit([&log]() -> coop::Async<void> {
            co_await coop::sleep_ms(1);
            log = log * 10 + 2;
        }));
        log = log * 10 + 1;
        co_await coop::sleep_ms(10);
        log = log * 10 + 9; // cancelled
    }(log),
                           &handle));
    check(runner.push_task([](coop::TaskHandle& handle) -> coop::Async<void> {
        co_await coop::sleep_ms(1);
        handle.cancel();
    }(handle)));
    check(runner.run());
    check(log == 12);
}

auto allocation_failure_test() -> void {
    // exhaust the heap, push_task must fail instead of crashing
    auto runner = coop::Runner();
    auto event  = coop::MultiEvent();
    auto pushed = size_t(0);
    auto done   = size_t(0);

    const auto waiter = [](coop::MultiEvent& event, size_t& done) -> coop::Async<void> {
        co_await event;
        done += 1;
    };
    while(runner.push_task(waiter(event, done))) {
        pushed += 1;
    }
    check(pushed > 0);
    // all waiters block on the event
    check(!runner.run());
    event.notify();
    check(runner.run());
    check(done == pushed);
    // memory is available again
    check(runner.push_task(waiter(event, done)));
    check(runner.push_task([](coop::MultiEvent& event) -> coop::Async<void> {
        event.notify();
        co_return;
    }(event)));
    check(runner.run());
    check(done == pushed + 1);
}
} // namespace

auto main() -> int {
    static unsigned char heap[1 << 20];
    noxx::set_heap(heap, sizeof(heap));

    single_event_test();
    single_event_prenotify_test();
    single_event_timeout_test();
    mutex_test();
    multi_event_test();
    multi_event_timeout_test();
    select_test();
    timer_order_test();
    ext_event_test();
    ext_event_timeout_test();
    ext_event_busy_test();
    ext_event_conflict_test();
    deadlock_test();
    exit_hook_test();
    allocation_failure_test();

    if(errors != 0) {
        printf("%zu checks failed\n", (::size_t)errors);
        return 1;
    }
    printf("pass\n");
    return 0;
}
