#pragma once
#include "cohandle.hpp"
#include "generator-pre.hpp"
#include "impl/base.hpp"
#include "task-handle-pre.hpp"

#if !defined(COOP_FREESTANDING)
#include <vector>

#if defined(_WIN32)
#include <winsock2.h>
#else
#include <poll.h>
#endif
#endif

// recycle task objects
// define COOP_NO_TASK_POOL to allocate every task individually
#if !defined(COOP_NO_TASK_POOL)
#if defined(__SANITIZE_ADDRESS__)
#define COOP_NO_TASK_POOL // keep use-after-free of tasks detectable
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define COOP_NO_TASK_POOL
#endif
#endif
#endif

namespace coop {
struct SingleEvent;
struct MultiEvent;
#if defined(COOP_FREESTANDING)
struct ExtAWaiter;
using ExtWaiter = ExtAWaiter;
#else
struct IOAWaiter;
using ExtWaiter = IOAWaiter;
#endif

enum class WaitKind : unsigned char {
    Running,
    Timer,
    SingleEvent,
    MultiEvent,
    Ext, // io in hosted mode, ExtEvent in freestanding mode
};

// async cleanup registered by coop::on_exit(), see exit-hook.hpp
struct ExitHook {
    ExitHook* next = nullptr;

    // pushes the cleanup coroutine as a child of the task
    virtual auto start(Runner& runner, Task& task) -> bool = 0;
    virtual ~ExitHook() {}
};

struct Task {
    std::coroutine_handle<> handle;  // outermost coroutine of this task
    std::coroutine_handle<> current; // innermost coroutine, which is resumed next
    Task*                   parent;
    TaskHandle*             user_handle = nullptr;
    // children, intrusive doubly linked list
    Task* first_child  = nullptr;
    Task* last_child   = nullptr;
    Task* prev_sibling = nullptr;
    Task* next_sibling = nullptr; // also used as free list link in Runner::free_tasks
    void* wait_object  = nullptr;
    bool* wait_result  = nullptr; // false on timeout, nullable
    Task* wait_prev    = nullptr;
    Task* wait_next    = nullptr;
    // pairing heap of timers
    uint64_t  deadline     = 0;
    size_t    timer_seq    = 0;
    Task*     heap_child   = nullptr;
    Task*     heap_next    = nullptr;
    Task*     heap_prev    = nullptr; // or parent if first child
    bool      timer_armed  = false;
    WaitKind  wait_kind    = WaitKind::Running;
    bool      handle_owned = true;
    bool      zombie       = false;
    bool      exiting      = false; // running exit hooks, never resumed again
    bool      destroying   = false; // the frame is being destroyed
    bool      transferring = false; // suspended to switch to `current`, resume it immediately
    bool      queued       = false; // in the ready queue
    Task*     ready_prev   = nullptr;
    Task*     ready_next   = nullptr;
    ExitHook* exit_hooks   = nullptr; // not started yet, lifo
    ExitHook* running_hook = nullptr; // kept until the hook finishes, since the coroutine may refer to it
};

struct Runner {
    // private
    static constexpr auto max_free_tasks = size_t(1024);
    static constexpr auto max_call_depth = size_t(128); // nested co_await resumed on the stack

    Task  root;
    Task* current_task = &root;
    // recycled task objects
    Task*  free_tasks      = nullptr;
    size_t free_task_count = 0;
    size_t call_depth      = 0;
    // runnable tasks, intrusive fifo
    Task*  ready_head  = nullptr;
    Task*  ready_tail  = nullptr;
    size_t ready_count = 0;
    Task*  timer_root  = nullptr;
    size_t timer_seq   = 0;
    Task*  ext_head    = nullptr;
    Task*  ext_tail    = nullptr;
    size_t ext_count   = 0;
#if defined(COOP_FREESTANDING)
    volatile bool ext_notified = false;
#else
    // poll buffers, reused to avoid allocations
    std::vector<pollfd> pollfds;
    std::vector<Task*>  polling_tasks;
#endif

    // private
#if !defined(COOP_FREESTANDING)
    auto dump_task_tree(const Task& task, int depth = 0) -> void;
#endif
    auto allocate_task() -> Task*;
    auto free_task(Task* task) -> void;
    auto free_tree(Task& task) -> void;
    auto link_child(Task& parent, Task& child) -> void;
    auto unlink_child(Task& child) -> void;
    auto enqueue(Task& task) -> void;
    auto dequeue() -> Task*;
    auto unlink_ready(Task& task) -> void;
    auto wake(Task& task) -> void;
    auto complete_wait(Task& task, bool ok) -> void;
    auto detach_waits(Task& task) -> void;
    auto advance_exit(Task& task) -> void;
    auto on_child_removed(Task& parent) -> void;
    auto timer_less(const Task& a, const Task& b) const -> bool;
    auto timer_meld(Task* a, Task* b) -> Task*;
    auto timer_merge_pairs(Task* first) -> Task*;
    auto timer_arm(Task& task, uint64_t deadline) -> void;
    auto timer_disarm(Task& task) -> void;
    auto timer_remove(Task& task) -> void;
    auto ext_link(Task& task) -> void;
    auto ext_unlink(Task& task) -> void;
    auto process_timers() -> uint64_t;
    auto process_ext(bool block, uint64_t deadline) -> void;
    auto run_tasks() -> void;
    auto wait_with_timeout(WaitKind kind, void* object, bool* result, uint64_t timeout) -> void;

    // coop internal
    template <CoHandleLike CoHandle>
    auto push_task(bool independent, bool transfer_handle, CoHandle& handle, TaskHandle* user_handle) -> bool;
    template <CoHandleLike CoHandle>
    auto push_task(Task& parent, bool transfer_handle, CoHandle& handle, TaskHandle* user_handle) -> bool;
    auto add_exit_hook(ExitHook* hook) -> void;
    auto destroy_task(Task& task) -> bool;
    auto remove_task(Task& task) -> bool;

    // for awaiters
    auto join(TaskHandle& handle) -> void;
    auto delay(uint64_t duration) -> void;
    auto event_wait(SingleEvent& event, bool* result, uint64_t timeout) -> void;
    auto event_notify(SingleEvent& event) -> void;
    auto event_wait(MultiEvent& event, bool* result, uint64_t timeout) -> void;
    auto event_notify(MultiEvent& event, size_t n) -> void;
    auto ext_wait(ExtWaiter& waiter, uint64_t timeout) -> void;

    // public
    template <CoGeneratorLike Generator>
    auto push_task(Generator generator, TaskHandle* user_handle = nullptr) -> bool;
    template <CoGeneratorLike Generator>
    auto push_dependent_task(Generator generator) -> bool;
    auto cancel_task(TaskHandle& handle) -> bool;
    // false on deadlock
    auto run() -> bool;

    Runner()                                 = default;
    Runner(const Runner&)                    = delete;
    auto operator=(const Runner&) -> Runner& = delete;
    ~Runner();
};

struct RunnerGetter {
    Runner* runner;

    auto await_ready() const -> bool {
        return false;
    }

    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) -> void {
        runner = caller_task.promise().runner;
    }

    auto await_resume() const -> Runner* {
        return runner;
    }
};

using reveal_runner = RunnerGetter;

struct NopAwaiter {
    auto await_ready() const -> bool {
        return false;
    }

    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle) -> void {
    }

    auto await_resume() const -> void {
    }
};

using yield = NopAwaiter;
} // namespace coop
