#pragma once
#include "frame-cache.hpp"
#include "generator.hpp"
#include "impl/utility.hpp"
#include "runner-pre.hpp"

#include "assert-def.hpp"

namespace coop {
struct FinalAwaiter {
    auto await_ready() const noexcept -> bool {
        return false;
    }

    template <class Promise>
    auto await_suspend(std::coroutine_handle<Promise> handle) const noexcept -> void {
        auto& promise = handle.promise();
        if(promise.caller == nullptr || promise.called) {
            // outermost coroutine of the task, or the caller is waiting in CoGenerator::await_suspend
            return;
        }
        // let the runner resume the awaiting coroutine
        const auto task    = promise.runner->current_task;
        task->current      = promise.caller;
        task->transferring = true;
    }

    auto await_resume() const noexcept -> void {
    }
};

struct PromiseBase {
    Runner*                 runner = nullptr;
    std::coroutine_handle<> caller;         // set if this coroutine is co_awaited by another coroutine
    bool                    called = false; // resumed directly from caller's CoGenerator::await_suspend

    static auto operator new(const size_t size) noexcept -> void* {
        return impl::allocate_frame(size);
    }

    static auto operator delete(void* const ptr, const size_t size) -> void {
        impl::deallocate_frame(ptr, size);
    }

    auto initial_suspend() -> std::suspend_always {
        return {};
    }

    auto final_suspend() noexcept -> FinalAwaiter {
        return {};
    }

    auto unhandled_exception() -> void {
        PANIC("unhandled exception in coroutine");
    }
};

template <class T>
struct Promise : PromiseBase {
    T data;

    auto get_return_object() -> CoGenerator<T> {
        return CoGenerator(*this);
    }

    static auto get_return_object_on_allocation_failure() -> CoGenerator<T> {
        return CoGenerator<T>();
    }

    auto yield_value(T data) -> std::suspend_always {
        this->data = impl::move(data);
        return {};
    }

    auto return_value(T data) -> void {
        this->data = impl::move(data);
    }
};

template <>
struct Promise<void> : PromiseBase {
    auto get_return_object() -> CoGenerator<void> {
        return CoGenerator(*this);
    }

    static auto get_return_object_on_allocation_failure() -> CoGenerator<void> {
        return CoGenerator<void>();
    }

    auto return_void() -> void {
    }
};
} // namespace coop

#include "assert-undef.hpp"
