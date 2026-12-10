#pragma once
#include <concepts>
#include <utility>

#include "cohandle.hpp"
#include "generator-pre.hpp"
#include "runner-pre.hpp"

namespace coop {
template <class F>
concept ExitHookFunction = std::invocable<F&> && std::same_as<std::invoke_result_t<F&>, CoGenerator<void>>;

struct [[nodiscard]] ExitHookRegisterer {
    ExitHook* hook;

    auto await_ready() const -> bool;
    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) -> bool;
    auto await_resume() const -> void;

    ExitHookRegisterer(ExitHook* hook);
    ExitHookRegisterer(ExitHookRegisterer&& o);
    ExitHookRegisterer(const ExitHookRegisterer&) = delete;
    ~ExitHookRegisterer();
};

// registers an async cleanup to the current task
// - the hook runs when the task finishes or is cancelled, as a child task of it
// - hooks run one by one in reverse order of registration, after the children of the task finished
// - the task is never resumed again, and its coroutine frame is destroyed after all hooks finished.
//   on cancellation the frame is kept as is, so the hook can refer to anything in it.
//   on normal completion local variables are already destroyed, only parameters are alive.
// - exit hooks cannot be cancelled. cancelling the task during them does nothing.
// - the TaskHandle of the task stays attached until the hooks finish, so join() waits for them.
//   dissociate() it before releasing the handle in the hook.
template <ExitHookFunction F>
auto on_exit(F func) -> ExitHookRegisterer;
auto on_exit(CoGenerator<void> generator) -> ExitHookRegisterer;
} // namespace coop
