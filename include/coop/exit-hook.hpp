#pragma once
#include "exit-hook-pre.hpp"
#include "generator.hpp"
#include "promise.hpp" // Promise<void> must be complete to push the generator
#include "runner.hpp"

namespace coop {
template <ExitHookFunction F>
struct ExitHookFunctionImpl : ExitHook {
    F func; // kept alive until the hook finishes, since lambda coroutines refer to their captures

    auto start(Runner& runner, Task& task) -> bool override;

    ExitHookFunctionImpl(F func);
};

struct ExitHookGeneratorImpl : ExitHook {
    CoGenerator<void> generator;

    auto start(Runner& runner, Task& task) -> bool override;

    ExitHookGeneratorImpl(CoGenerator<void> generator);
};

template <ExitHookFunction F>
inline auto ExitHookFunctionImpl<F>::start(Runner& runner, Task& task) -> bool {
    auto generator = func();
    return runner.push_task(task, true, generator.handle, nullptr);
}

template <ExitHookFunction F>
inline ExitHookFunctionImpl<F>::ExitHookFunctionImpl(F func)
    : func(impl::move(func)) {
}

inline auto ExitHookGeneratorImpl::start(Runner& runner, Task& task) -> bool {
    return runner.push_task(task, true, generator.handle, nullptr);
}

inline ExitHookGeneratorImpl::ExitHookGeneratorImpl(CoGenerator<void> generator)
    : generator(impl::move(generator)) {
}

inline auto ExitHookRegisterer::await_ready() const -> bool {
    return false;
}

template <CoHandleLike CoHandle>
inline auto ExitHookRegisterer::await_suspend(CoHandle caller_task) -> bool {
    if(hook != nullptr) {
        caller_task.promise().runner->add_exit_hook(impl::exchange(hook, nullptr));
        registered = true;
    }
    return false; // continue without suspension
}

inline auto ExitHookRegisterer::await_resume() const -> bool {
    return registered;
}

inline ExitHookRegisterer::ExitHookRegisterer(ExitHook* const hook)
    : hook(hook) {
}

inline ExitHookRegisterer::ExitHookRegisterer(ExitHookRegisterer&& o)
    : hook(impl::exchange(o.hook, nullptr)),
      registered(o.registered) {
}

inline ExitHookRegisterer::~ExitHookRegisterer() {
    impl::destroy(hook);
}

template <ExitHookFunction F>
inline auto on_exit(F func) -> ExitHookRegisterer {
    return ExitHookRegisterer(impl::create<ExitHookFunctionImpl<F>>(impl::move(func)));
}

inline auto on_exit(CoGenerator<void> generator) -> ExitHookRegisterer {
    if(generator.handle == nullptr) {
        return ExitHookRegisterer(nullptr);
    }
    return ExitHookRegisterer(impl::create<ExitHookGeneratorImpl>(impl::move(generator)));
}
} // namespace coop
