#pragma once
#include "exit-hook-pre.hpp"
#include "generator.hpp"
#include "promise.hpp" // Promise<void> must be complete to push the generator
#include "runner.hpp"

namespace coop {
template <ExitHookFunction F>
struct ExitHookFunctionImpl : ExitHook {
    F func; // kept alive until the hook finishes, since lambda coroutines refer to their captures

    auto start(Runner& runner, Task& task) -> void override;

    ExitHookFunctionImpl(F func);
};

struct ExitHookGeneratorImpl : ExitHook {
    CoGenerator<void> generator;

    auto start(Runner& runner, Task& task) -> void override;

    ExitHookGeneratorImpl(CoGenerator<void> generator);
};

template <ExitHookFunction F>
inline auto ExitHookFunctionImpl<F>::start(Runner& runner, Task& task) -> void {
    auto generator = func();
    runner.push_task(task, true, generator.handle, nullptr, 0);
}

template <ExitHookFunction F>
inline ExitHookFunctionImpl<F>::ExitHookFunctionImpl(F func)
    : func(std::move(func)) {
}

inline auto ExitHookGeneratorImpl::start(Runner& runner, Task& task) -> void {
    runner.push_task(task, true, generator.handle, nullptr, 0);
}

inline ExitHookGeneratorImpl::ExitHookGeneratorImpl(CoGenerator<void> generator)
    : generator(std::move(generator)) {
}

inline auto ExitHookRegisterer::await_ready() const -> bool {
    return false;
}

template <CoHandleLike CoHandle>
inline auto ExitHookRegisterer::await_suspend(CoHandle caller_task) -> bool {
    caller_task.promise().runner->add_exit_hook(std::exchange(hook, nullptr));
    return false; // continue without suspension
}

inline auto ExitHookRegisterer::await_resume() const -> void {
}

inline ExitHookRegisterer::ExitHookRegisterer(ExitHook* const hook)
    : hook(hook) {
}

inline ExitHookRegisterer::ExitHookRegisterer(ExitHookRegisterer&& o)
    : hook(std::exchange(o.hook, nullptr)) {
}

inline ExitHookRegisterer::~ExitHookRegisterer() {
    delete hook;
}

template <ExitHookFunction F>
inline auto on_exit(F func) -> ExitHookRegisterer {
    return ExitHookRegisterer(new ExitHookFunctionImpl<F>(std::move(func)));
}

inline auto on_exit(CoGenerator<void> generator) -> ExitHookRegisterer {
    return ExitHookRegisterer(new ExitHookGeneratorImpl(std::move(generator)));
}
} // namespace coop
