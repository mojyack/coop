// measures scheduling overhead of coop::Runner
// usage: overhead [scale]
//   scale: multiplier for iteration counts (default 1.0)
#include <chrono>
#include <coroutine>
#include <cstdlib>
#include <print>
#include <vector>

#include <coop/generator.hpp>
#include <coop/promise.hpp>
#include <coop/runner.hpp>
#include <coop/single-event.hpp>

namespace {
auto scale = 1.0;

// keeps the compiler from optimizing away benchmark loops
auto sink = size_t(0);

auto scaled(const size_t n) -> size_t {
    return std::max(size_t(n * scale), size_t(1));
}

// minimal coroutine without runner, used as a baseline
struct RawCoroutine {
    struct promise_type {
        auto get_return_object() -> RawCoroutine {
            return RawCoroutine{std::coroutine_handle<promise_type>::from_promise(*this)};
        }
        auto initial_suspend() -> std::suspend_always {
            return {};
        }
        auto final_suspend() noexcept -> std::suspend_always {
            return {};
        }
        auto return_void() -> void {
        }
        auto unhandled_exception() -> void {
            std::terminate();
        }
    };

    std::coroutine_handle<promise_type> handle;
};

auto raw_loop() -> RawCoroutine {
    while(true) {
        sink += 1;
        co_await std::suspend_always();
    }
}

[[gnu::noinline]] auto plain_func() -> void {
    sink += 1;
}

[[gnu::noinline]] auto raw_trivial() -> RawCoroutine {
    sink += 1;
    co_return;
}

auto yielder(const size_t n) -> coop::Async<void> {
    for(auto i = 0uz; i < n; i += 1) {
        sink += 1;
        co_await coop::yield();
    }
}

auto trivial() -> coop::Async<void> {
    sink += 1;
    co_return;
}

auto waiter(coop::SingleEvent& event) -> coop::Async<void> {
    co_await event;
}

// benchmarks
// each function returns the number of operations performed

auto raw_resume_bench(coop::Runner& /*runner*/) -> size_t {
    const auto n    = scaled(10'000'000);
    auto       coro = raw_loop();
    for(auto i = 0uz; i < n; i += 1) {
        coro.handle.resume();
    }
    coro.handle.destroy();
    return n;
}

auto func_call_bench(coop::Runner& /*runner*/) -> size_t {
    const auto n = scaled(100'000'000);
    for(auto i = 0uz; i < n; i += 1) {
        plain_func();
    }
    return n;
}

auto raw_lifecycle_bench(coop::Runner& /*runner*/) -> size_t {
    // create + resume + destroy, lower bound of co_await
    const auto n = scaled(10'000'000);
    for(auto i = 0uz; i < n; i += 1) {
        auto coro = raw_trivial();
        coro.handle.resume();
        coro.handle.destroy();
    }
    return n;
}

auto yield_bench(coop::Runner& runner) -> size_t {
    const auto n = scaled(1'000'000);
    runner.push_task(yielder(n));
    runner.run();
    return n;
}

auto yield_100_tasks_bench(coop::Runner& runner) -> size_t {
    const auto tasks = 100uz;
    const auto n     = scaled(10'000);
    for(auto i = 0uz; i < tasks; i += 1) {
        runner.push_task(yielder(n));
    }
    runner.run();
    return tasks * n;
}

auto yield_with_idle_tasks(coop::Runner& runner, const size_t idle_tasks) -> size_t {
    const auto n      = scaled(10'000'000 / (idle_tasks + 10));
    auto       events = std::vector<coop::SingleEvent>(idle_tasks);
    for(auto& event : events) {
        runner.push_task(waiter(event));
    }
    struct Local {
        static auto main(std::vector<coop::SingleEvent>& events, const size_t n) -> coop::Async<void> {
            co_await yielder(n);
            for(auto& event : events) {
                event.notify();
            }
        }
    };
    runner.push_task(Local::main(events, n));
    runner.run();
    return n;
}

auto yield_10_idle_bench(coop::Runner& runner) -> size_t {
    return yield_with_idle_tasks(runner, 10);
}

auto yield_100_idle_bench(coop::Runner& runner) -> size_t {
    return yield_with_idle_tasks(runner, 100);
}

auto yield_1000_idle_bench(coop::Runner& runner) -> size_t {
    return yield_with_idle_tasks(runner, 1000);
}

auto push_task_bench(coop::Runner& runner) -> size_t {
    const auto n = scaled(1'000'000);
    for(auto i = 0uz; i < n; i += 1) {
        runner.push_task(trivial());
    }
    runner.run();
    return n;
}

auto co_await_bench(coop::Runner& runner) -> size_t {
    struct Local {
        static auto main(const size_t n) -> coop::Async<void> {
            for(auto i = 0uz; i < n; i += 1) {
                co_await trivial();
            }
        }
    };
    const auto n = scaled(1'000'000);
    runner.push_task(Local::main(n));
    runner.run();
    return n;
}

auto runner_await_bench(coop::Runner& runner) -> size_t {
    struct Local {
        static auto main(const size_t n) -> coop::Async<void> {
            auto& runner = *co_await coop::reveal_runner();
            for(auto i = 0uz; i < n; i += 1) {
                runner.await(trivial());
            }
        }
    };
    const auto n = scaled(1'000'000);
    runner.push_task(Local::main(n));
    runner.run();
    return n;
}

auto single_event_pingpong_bench(coop::Runner& runner) -> size_t {
    struct Local {
        static auto ping(coop::SingleEvent& tx, coop::SingleEvent& rx, const size_t n) -> coop::Async<void> {
            for(auto i = 0uz; i < n; i += 1) {
                tx.notify();
                co_await rx;
            }
        }
        static auto pong(coop::SingleEvent& rx, coop::SingleEvent& tx, const size_t n) -> coop::Async<void> {
            for(auto i = 0uz; i < n; i += 1) {
                co_await rx;
                tx.notify();
            }
        }
    };
    const auto n      = scaled(1'000'000);
    auto       event1 = coop::SingleEvent();
    auto       event2 = coop::SingleEvent();
    runner.push_task(Local::ping(event1, event2, n));
    runner.push_task(Local::pong(event1, event2, n));
    runner.run();
    return n;
}

#define bench(name) \
    std::pair { #name, &name##_bench }
const auto benches = std::array{
    bench(func_call),
    bench(raw_resume),
    bench(raw_lifecycle),
    bench(yield),
    bench(yield_100_tasks),
    bench(yield_10_idle),
    bench(yield_100_idle),
    bench(yield_1000_idle),
    bench(push_task),
    bench(co_await),
    bench(runner_await),
    bench(single_event_pingpong),
};
} // namespace

auto main(const int argc, const char* const* argv) -> int {
    if(argc == 2) {
        scale = std::strtod(argv[1], NULL);
        if(scale <= 0.0) {
            std::println(stderr, "invalid scale {}", argv[1]);
            return 1;
        }
    }

    std::println("{:<24} {:>12} {:>12} {:>12}", "name", "ops", "total(ms)", "ns/op");
    for(const auto& [name, func] : benches) {
        auto       runner  = coop::Runner();
        const auto begin   = std::chrono::steady_clock::now();
        const auto ops     = func(runner);
        const auto elapsed = std::chrono::steady_clock::now() - begin;
        const auto ns      = std::chrono::duration<double, std::nano>(elapsed).count();
        std::println("{:<24} {:>12} {:>12.3f} {:>12.2f}", name, ops, ns / 1e6, ns / double(ops));
    }
    if(sink == 0) {
        std::println("unreachable");
    }
    return 0;
}
