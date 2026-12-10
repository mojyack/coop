#pragma once
#include <coroutine>
#include <utility>

#include "cohandle.hpp"
#include "promise-pre.hpp"
#include "runner.hpp"

namespace coop {
template <class T>
struct Promise;

template <class T>
struct [[nodiscard]] CoGenerator {
    using promise_type = Promise<T>;

    std::coroutine_handle<promise_type> handle;

    auto await_ready() const -> bool {
        return false;
    }

    // run the child inline in the caller's task
    // the child returns to the caller in its final_suspend
    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) -> void {
        auto&      promise = handle.promise();
        const auto runner  = caller_task.promise().runner;
        promise.runner     = runner;
        promise.caller     = caller_task;
        const auto task    = runner->current_task;
        task->current      = handle;
        task->transferring = true;
    }

    auto await_resume() const -> decltype(auto) {
        auto& promise = handle.promise();
        if constexpr(PromiseWithRetValue<decltype(promise)>) {
            return std::move(handle.promise().data);
        } else {
            return;
        }
    }

    auto operator=(CoGenerator&) -> CoGenerator& = delete;

    auto operator=(CoGenerator&& other) -> CoGenerator& {
        handle = std::exchange(other.handle, nullptr);
        return *this;
    }

    CoGenerator() = default;

    CoGenerator(CoGenerator&) = delete;

    CoGenerator(CoGenerator&& o)
        : handle(std::exchange(o.handle, nullptr)) {
    }

    CoGenerator(promise_type& promise)
        : handle(std::coroutine_handle<promise_type>::from_promise(promise)) {
    }

    ~CoGenerator() {
        if(handle != nullptr) {
            handle.destroy();
        }
    }
};

template <class T>
using Async = CoGenerator<T>;
} // namespace coop
