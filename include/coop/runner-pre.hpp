#pragma once
#include <chrono>
#include <coroutine>
#include <span>
#include <thread>
#include <variant>
#include <vector>

#if defined(_WIN32)
#include <winsock2.h>
#else
#include <poll.h>
#endif

// recycle task objects
// define COOP_NO_TASK_POOL to allocate every task with new
#if !defined(COOP_NO_TASK_POOL)
#if defined(__SANITIZE_ADDRESS__)
#define COOP_NO_TASK_POOL // keep use-after-free of tasks detectable
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define COOP_NO_TASK_POOL
#endif
#endif
#endif

#include "cohandle.hpp"
#include "generator-pre.hpp"
#include "task-handle-pre.hpp"

namespace coop {
struct IOWaitResult;
struct SingleEvent;
struct MultiEvent;

#if defined(_WIN32)
using IOHandle = SOCKET;
#else
using IOHandle = int;
#endif

struct Running {
};

struct ByTimer {
    std::chrono::steady_clock::time_point suspend_until;
    size_t                                seq;   // tie breaker, earlier delay() first
    size_t                                index; // position in Runner::timers
};

struct BySingleEvent {
    SingleEvent* event;
};

struct ByMultiEvent {
    MultiEvent* event;
};

struct ByIO {
    IOWaitResult* result;
    IOHandle      file;
    bool          read;
    bool          write;
    size_t        index; // position in Runner::io_tasks
};

struct ByAwaiting {
};

using SuspendReason = std::variant<Running, ByTimer, BySingleEvent, ByMultiEvent, ByIO, ByAwaiting>;

constexpr auto running_index         = 0;
constexpr auto by_timer_index        = 1;
constexpr auto by_single_event_index = 2;
constexpr auto by_multi_event_index  = 3;
constexpr auto by_io_index           = 4;
constexpr auto by_awaiting_index     = 5;

// async cleanup registered by coop::on_exit(), see exit-hook.hpp
struct ExitHook {
    ExitHook* next = nullptr;

    // pushes the cleanup coroutine as a child of the task
    virtual auto start(Runner& runner, Task& task) -> void = 0;
    virtual ~ExitHook() {}
};

struct Task {
    std::coroutine_handle<> handle;  // outermost coroutine of this task
    std::coroutine_handle<> current; // innermost coroutine, which is resumed next
    Task*                   parent;
    TaskHandle*             user_handle = nullptr;
    // children, intrusive doubly linked list
    Task*         first_child  = nullptr;
    Task*         last_child   = nullptr;
    Task*         prev_sibling = nullptr;
    Task*         next_sibling = nullptr; // also used as free list link in Runner::free_tasks
    size_t        objective_of = 0;
    SuspendReason suspend_reason;
    bool          handle_owned = true;
    bool          zombie       = false;
    bool          exiting      = false; // running exit hooks, never resumed again
    bool          transferring = false; // suspended to switch to `current`, resume it immediately
    bool          queued       = false; // in the ready queue
    Task*         ready_prev   = nullptr;
    Task*         ready_next   = nullptr;
    ExitHook*     exit_hooks   = nullptr; // not started yet, lifo
    ExitHook*     running_hook = nullptr; // kept until the hook finishes, since the coroutine may refer to it
};

struct Runner {
    // private
    using sc = std::chrono::steady_clock;

    static constexpr auto max_free_tasks = size_t(1024);
    static constexpr auto max_call_depth = size_t(128); // nested co_await resumed on the stack

    Task  root;
    Task* current_task = &root;
    // recycled task objects
    Task*             free_tasks      = nullptr;
    size_t            free_task_count = 0;
    size_t            loop_count      = 0;
    size_t            call_depth      = 0;
    std::vector<bool> objective_task_finished;
    // runnable tasks, intrusive fifo
    Task*  ready_head  = nullptr;
    Task*  ready_tail  = nullptr;
    size_t ready_count = 0;
    // tasks waiting for timer, binary min-heap ordered by deadline
    std::vector<Task*> timers;
    size_t             timer_seq = 0;
    // tasks waiting for io
    std::vector<Task*> io_tasks;
    // poll buffers, reused to avoid allocations
    std::vector<pollfd> pollfds;
    std::vector<Task*>  polling_tasks;

    // private
    auto dump_task_tree(const Task& task, int depth = 0) -> void;
    auto allocate_task() -> Task*;
    auto free_task(Task* task) -> void;
    auto free_tree(Task& task) -> void;
    auto link_child(Task& parent, Task& child) -> void;
    auto unlink_child(Task& child) -> void;
    auto enqueue(Task& task) -> void;
    auto dequeue() -> Task*;
    auto unlink_ready(Task& task) -> void;
    auto wake(Task& task) -> void;
    auto detach_waits(Task& task) -> void;
    auto advance_exit(Task& task) -> void;
    auto on_child_removed(Task& parent) -> void;
    auto timer_less(size_t a, size_t b) const -> bool;
    auto timer_swap(size_t a, size_t b) -> void;
    auto timer_sift_up(size_t i) -> void;
    auto timer_sift_down(size_t i) -> void;
    auto timer_push(Task& task) -> void;
    auto timer_remove(Task& task) -> void;
    auto io_remove(Task& task) -> void;
    auto process_timers() -> sc::duration;
    auto poll_io(int timeout_ms) -> void;
    auto run_tasks() -> void;

    // coop internal
    template <CoHandleLike CoHandle>
    auto push_task(bool independent, bool transfer_handle, CoHandle& handle, TaskHandle* user_handle, size_t objective_of) -> void;
    template <CoHandleLike CoHandle>
    auto push_task(Task& parent, bool transfer_handle, CoHandle& handle, TaskHandle* user_handle, size_t objective_of) -> void;
    auto add_exit_hook(ExitHook* hook) -> void;
    auto destroy_task(Task& task) -> bool;
    auto remove_task(Task& task) -> bool;

    // for awaiters
    auto join(TaskHandle& handle) -> void;
    auto delay(std::chrono::steady_clock::duration duration) -> void;
    auto event_wait(SingleEvent& event) -> void;
    auto event_notify(SingleEvent& event) -> void;
    auto event_wait(MultiEvent& event) -> void;
    auto event_notify(MultiEvent& event, size_t n) -> void;
    auto io_wait(IOHandle fd, bool read, bool write, IOWaitResult& result) -> void;

    // public
    template <CoGeneratorLike Generator>
    auto push_task(Generator generator, TaskHandle* user_handle = nullptr) -> void;
    template <CoGeneratorLike Generator>
    auto push_dependent_task(Generator generator) -> void;
    template <CoGeneratorLike Generator>
    auto await(Generator generator) -> decltype(auto);
    auto cancel_task(TaskHandle& handle) -> bool;
    auto run() -> void;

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
