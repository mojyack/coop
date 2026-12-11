#pragma once
#include "cohandle.hpp"
#include "impl/utility.hpp"
#include "promise-pre.hpp"
#include "runner.hpp"

#include "assert-def.hpp"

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

    // run the child in the caller's task
    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) -> bool {
        ASSERT(handle != nullptr, "co_await on a generator whose frame allocation failed");
        auto&      promise = handle.promise();
        const auto runner  = caller_task.promise().runner;
        promise.runner     = runner;
        promise.caller     = caller_task;
        const auto task    = runner->current_task;
        task->current      = handle;
        if(task->zombie || task->exiting) {
            // cancelled, do not start the child. suspend to let run_tasks remove the task
            return true;
        }
        if(runner->call_depth >= Runner::max_call_depth) {
            // let run_tasks resume the child, to bound the stack usage
            task->transferring = true;
            return true;
        }
        // resume the child like a function call
        promise.called = true;
        runner->call_depth += 1;
        handle.resume();
        runner->call_depth -= 1;
        if(handle.done()) {
            // finished without suspension, continue the caller
            task->current = caller_task;
            return task->zombie || task->exiting; // suspend to let run_tasks remove it
        }
        // the child suspended, the caller is resumed in the child's final_suspend
        promise.called = false;
        return true;
    }

    auto await_resume() const -> decltype(auto) {
        auto& promise = handle.promise();
        if constexpr(PromiseWithRetValue<decltype(promise)>) {
            return impl::move(handle.promise().data);
        } else {
            return;
        }
    }

    auto operator=(CoGenerator&) -> CoGenerator& = delete;

    auto operator=(CoGenerator&& other) -> CoGenerator& {
        handle = impl::exchange(other.handle, nullptr);
        return *this;
    }

    CoGenerator() = default;

    CoGenerator(CoGenerator&) = delete;

    CoGenerator(CoGenerator&& o)
        : handle(impl::exchange(o.handle, nullptr)) {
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

#include "assert-undef.hpp"
