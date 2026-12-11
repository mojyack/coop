#pragma once
#include "generator.hpp"
#include "impl/utility.hpp"
#include "promise.hpp"
#include "runner.hpp"
#include "single-event.hpp"
#include "task-handle.hpp"

namespace coop {
// returns the index of the first finished task, or the number of tasks on allocation failure
template <class... T>
    requires(impl::is_same<impl::RemoveReference<T>, coop::Async<void>> && ...)
auto select(T&&... args) -> coop::Async<size_t> {
    constexpr auto    n             = sizeof...(T);
    coop::Async<void> tasks[n]      = {impl::forward<T>(args)...};
    coop::TaskHandle  handles[n]    = {};
    auto              done          = coop::SingleEvent();
    auto              complete      = n;
    auto              task_template = [&](const size_t index) -> coop::Async<void> {
        co_await tasks[index];
        complete = index;
        done.notify();
    };
    auto& runner = *co_await coop::reveal_runner();
    auto  pushed = 0uz;
    while(pushed < n && runner.push_task(task_template(pushed), &handles[pushed])) {
        pushed += 1;
    }
    if(pushed == n) {
        co_await done;
    }
    for(auto i = 0uz; i < pushed; i += 1) {
        handles[i].cancel();
    }
    co_return complete;
}
} // namespace coop
