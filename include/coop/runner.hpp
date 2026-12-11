#pragma once
#include "impl/alloc.hpp"
#include "impl/utility.hpp"
#include "multi-event-pre.hpp"
#include "platform.hpp"
#include "promise-pre.hpp"
#include "runner-pre.hpp"
#include "single-event-pre.hpp"
#include "task-handle-pre.hpp"

#if defined(COOP_FREESTANDING)
#include "ext-event-pre.hpp"
#else
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>
#include <string>
#include <thread>

#include "io-pre.hpp"
#endif

#include "assert-def.hpp"

namespace coop {
namespace impl {
#if !defined(COOP_FREESTANDING)
inline auto revents_to_io_result(const short revents) -> IOWaitResult {
    return IOWaitResult{
        .read      = bool(revents & POLLIN),
        .write     = bool(revents & POLLOUT),
        .error     = bool(revents & (POLLHUP | POLLERR | POLLNVAL)),
        .timed_out = false,
    };
}
#endif

inline auto timeout_to_deadline(const uint64_t timeout) -> uint64_t {
    if(timeout == time_infinite) {
        return time_infinite;
    }
    const auto now = now_us();
    return timeout >= time_infinite - now ? time_infinite : now + timeout;
}

inline auto wait_list_append(Task*& head, Task*& tail, Task& task) -> void {
    task.wait_prev                             = tail;
    task.wait_next                             = nullptr;
    (tail != nullptr ? tail->wait_next : head) = &task;
    tail                                       = &task;
}

inline auto wait_list_remove(Task*& head, Task*& tail, Task& task) -> void {
    (task.wait_prev != nullptr ? task.wait_prev->wait_next : head) = task.wait_next;
    (task.wait_next != nullptr ? task.wait_next->wait_prev : tail) = task.wait_prev;
    task.wait_prev                                                 = nullptr;
    task.wait_next                                                 = nullptr;
}
} // namespace impl

#if !defined(COOP_FREESTANDING)
inline auto Runner::dump_task_tree(const Task& task, int depth) -> void {
    const auto indent = std::string(depth, ' ');
    std::println("{}- task={} parent={} wait={} zombie={} exiting={}", indent, (void*)&task, (void*)task.parent, int(task.wait_kind), task.zombie, task.exiting);
    for(auto child = task.first_child; child != nullptr; child = child->next_sibling) {
        dump_task_tree(*child, depth + 2);
    }
}
#endif

inline auto Runner::allocate_task() -> Task* {
#if defined(COOP_NO_TASK_POOL)
    return impl::create<Task>();
#else
    if(free_tasks == nullptr) {
        return impl::create<Task>();
    }
    const auto task = impl::exchange(free_tasks, free_tasks->next_sibling);
    free_task_count -= 1;
    *task = Task();
    return task;
#endif
}

inline auto Runner::free_task(Task* const task) -> void {
#if defined(COOP_NO_TASK_POOL)
    impl::destroy(task);
#else
    if(free_task_count >= max_free_tasks) {
        impl::destroy(task);
        return;
    }
    task->next_sibling = impl::exchange(free_tasks, task);
    free_task_count += 1;
#endif
}

inline auto Runner::free_tree(Task& task) -> void {
    for(auto child = task.first_child; child != nullptr;) {
        const auto next = child->next_sibling;
        free_tree(*child);
        while(child->exit_hooks != nullptr) {
            impl::destroy(impl::exchange(child->exit_hooks, child->exit_hooks->next));
        }
        impl::destroy(child->running_hook);
        impl::destroy(child);
        child = next;
    }
}

inline auto Runner::link_child(Task& parent, Task& child) -> void {
    child.parent       = &parent;
    child.prev_sibling = parent.last_child;
    child.next_sibling = nullptr;
    if(parent.last_child != nullptr) {
        parent.last_child->next_sibling = &child;
    } else {
        parent.first_child = &child;
    }
    parent.last_child = &child;
}

inline auto Runner::unlink_child(Task& child) -> void {
    auto& parent                                                                            = *child.parent;
    (child.prev_sibling != nullptr ? child.prev_sibling->next_sibling : parent.first_child) = child.next_sibling;
    (child.next_sibling != nullptr ? child.next_sibling->prev_sibling : parent.last_child)  = child.prev_sibling;
    child.prev_sibling                                                                      = nullptr;
    child.next_sibling                                                                      = nullptr;
}

inline auto Runner::enqueue(Task& task) -> void {
    if(task.queued) {
        return;
    }
    task.queued     = true;
    task.ready_prev = ready_tail;
    task.ready_next = nullptr;
    if(ready_tail != nullptr) {
        ready_tail->ready_next = &task;
    } else {
        ready_head = &task;
    }
    ready_tail = &task;
    ready_count += 1;
}

inline auto Runner::dequeue() -> Task* {
    const auto task = ready_head;
    if(task != nullptr) {
        unlink_ready(*task);
    }
    return task;
}

inline auto Runner::unlink_ready(Task& task) -> void {
    (task.ready_prev != nullptr ? task.ready_prev->ready_next : ready_head) = task.ready_next;
    (task.ready_next != nullptr ? task.ready_next->ready_prev : ready_tail) = task.ready_prev;
    task.ready_prev                                                         = nullptr;
    task.ready_next                                                         = nullptr;
    task.queued                                                             = false;
    ready_count -= 1;
}

inline auto Runner::wake(Task& task) -> void {
    task.wait_kind   = WaitKind::Running;
    task.wait_object = nullptr;
    task.wait_result = nullptr;
    if(task.exiting) {
        // suspended again after it cancelled itself, never resume it
        return;
    }
    // tasks with children are resumed after all children finished
    if(task.first_child == nullptr) {
        enqueue(task);
    }
}

inline auto Runner::complete_wait(Task& task, const bool ok) -> void {
    const auto result = task.wait_result;
    detach_waits(task);
    if(result != nullptr) {
        *result = ok;
    }
    wake(task);
}

inline auto Runner::on_child_removed(Task& parent) -> void {
    if(&parent == &root || parent.first_child != nullptr) {
        return;
    }
    if(parent.exiting) {
        // previous exit hook (or remaining child) finished
        advance_exit(parent);
        return;
    }
    if(parent.zombie) {
        // a cancelled task kept only for its children, never resume it
        // the running one is removed by run_tasks
        if(&parent != current_task) {
            remove_task(parent);
        }
        return;
    }
    if(parent.wait_kind == WaitKind::Running) {
        enqueue(parent);
    }
}

inline auto Runner::timer_less(const Task& a, const Task& b) const -> bool {
    return a.deadline != b.deadline ? a.deadline < b.deadline : a.timer_seq < b.timer_seq;
}

inline auto Runner::timer_meld(Task* a, Task* b) -> Task* {
    if(a == nullptr) {
        return b;
    }
    if(b == nullptr) {
        return a;
    }
    if(timer_less(*b, *a)) {
        impl::swap(a, b);
    }
    // make b the first child of a
    b->heap_prev = a;
    b->heap_next = a->heap_child;
    if(a->heap_child != nullptr) {
        a->heap_child->heap_prev = b;
    }
    a->heap_child = b;
    return a;
}

inline auto Runner::timer_merge_pairs(Task* first) -> Task* {
    // two pass merge. pairs are collected in reverse order using heap_next
    auto pairs = (Task*)nullptr;
    while(first != nullptr) {
        const auto a = first;
        const auto b = a->heap_next;
        a->heap_prev = nullptr;
        a->heap_next = nullptr;
        if(b == nullptr) {
            a->heap_next = pairs;
            pairs        = a;
            break;
        }
        first        = b->heap_next;
        b->heap_prev = nullptr;
        b->heap_next = nullptr;
        const auto m = timer_meld(a, b);
        m->heap_next = pairs;
        pairs        = m;
    }
    auto result = (Task*)nullptr;
    while(pairs != nullptr) {
        const auto next  = pairs->heap_next;
        pairs->heap_next = nullptr;
        result           = timer_meld(result, pairs);
        pairs            = next;
    }
    return result;
}

inline auto Runner::timer_arm(Task& task, const uint64_t deadline) -> void {
    task.deadline    = deadline;
    task.timer_seq   = timer_seq;
    task.timer_armed = true;
    task.heap_child  = nullptr;
    task.heap_next   = nullptr;
    task.heap_prev   = nullptr;
    timer_seq += 1;
    timer_root = timer_meld(timer_root, &task);
}

inline auto Runner::timer_disarm(Task& task) -> void {
    if(task.timer_armed) {
        timer_remove(task);
    }
}

inline auto Runner::timer_remove(Task& task) -> void {
    task.timer_armed = false;
    if(&task == timer_root) {
        timer_root = timer_merge_pairs(task.heap_child);
    } else {
        const auto prev                                                  = task.heap_prev;
        (prev->heap_child == &task ? prev->heap_child : prev->heap_next) = task.heap_next;
        if(task.heap_next != nullptr) {
            task.heap_next->heap_prev = prev;
        }
        task.heap_prev = nullptr;
        task.heap_next = nullptr;
        timer_root     = timer_meld(timer_root, timer_merge_pairs(task.heap_child));
    }
    task.heap_child = nullptr;
}

inline auto Runner::ext_link(Task& task) -> void {
    impl::wait_list_append(ext_head, ext_tail, task);
    ext_count += 1;
}

inline auto Runner::ext_unlink(Task& task) -> void {
    impl::wait_list_remove(ext_head, ext_tail, task);
    ext_count -= 1;
}

inline auto Runner::process_timers() -> uint64_t {
    if(timer_root == nullptr) {
        return time_infinite;
    }
    const auto now = impl::now_us();
    while(timer_root != nullptr) {
        auto& task = *timer_root;
        if(task.deadline > now) {
            return task.deadline;
        }
        complete_wait(task, false);
    }
    return time_infinite;
}

#if defined(COOP_FREESTANDING)
inline auto Runner::process_ext(const bool block, const uint64_t deadline) -> void {
    // clear before checking, not to lose notifications
    ext_notified = false;
    auto woken   = false;
    for(auto task = ext_head; task != nullptr;) {
        const auto next  = task->wait_next;
        auto&      event = *((ExtAWaiter*)task->wait_object)->event;
        if(event.available()) {
            complete_wait(*task, true);
            woken = true;
        }
        task = next;
    }
    if(woken || !block || ext_notified) {
        return;
    }
    DEBUG("idle until {}", deadline);
    idle(deadline);
}
#else
inline auto Runner::process_ext(const bool block, const uint64_t deadline) -> void {
    if(ext_count == 0) {
        // sleep precisely instead of poll()
        if(block && deadline != time_infinite) {
            DEBUG("sleeping until {}", deadline);
            if(const auto now = impl::now_us(); deadline > now) {
                std::this_thread::sleep_for(std::chrono::microseconds(deadline - now));
            }
        }
        return;
    }

    auto timeout_ms = 0;
    if(block) {
        if(deadline == time_infinite) {
            timeout_ms = -1;
        } else {
            const auto now = impl::now_us();
            const auto us  = deadline > now ? deadline - now : 0;
            // round up
            constexpr auto max_ms = uint64_t(std::numeric_limits<int>::max() - 1);
            timeout_ms            = int(std::min((us + 999) / 1000, max_ms));
        }
    }

    pollfds.clear();
    polling_tasks.clear();
    for(auto task = ext_head; task != nullptr; task = task->wait_next) {
        const auto& io = *(IOAWaiter*)task->wait_object;
        pollfds.push_back(pollfd{io.file, short((io.read ? POLLIN : 0) | (io.write ? POLLOUT : 0)), 0});
        polling_tasks.push_back(task);
    }
    DEBUG("poll start timeout={}", timeout_ms);
#if defined(_WIN32)
    const auto nfds = WSAPoll(pollfds.data(), pollfds.size(), timeout_ms);
    ASSERT(nfds != SOCKET_ERROR, "poll failed errno={}", WSAGetLastError());
#else
    const auto nfds = poll(pollfds.data(), pollfds.size(), timeout_ms);
    ASSERT(nfds >= 0 || errno == EINTR, "poll failed errno={}({})", errno, strerror(errno));
#endif
    DEBUG("poll done count={}", nfds);
    for(auto i = 0, c = 0; i < int(pollfds.size()) && c < nfds; i += 1) {
        if(pollfds[i].revents == 0) {
            continue;
        }
        c += 1;
        auto& task = *polling_tasks[i];
        auto& io   = *(IOAWaiter*)task.wait_object;
        io.result  = impl::revents_to_io_result(pollfds[i].revents);
        complete_wait(task, true);
    }
}
#endif

inline auto Runner::run_tasks() -> void {
    // resume at most as many tasks as queued before this call, so that yielding tasks cannot starve timers and external events
    // tasks queued during this call can still be resumed in this call, if queued ones are cancelled meanwhile
    for(auto n = ready_count; n > 0 && ready_head != nullptr; n -= 1) {
        auto& task = *dequeue();
        DEBUG("resuming task={} handle={} current={}", (void*)&task, task.handle.address(), task.current.address());
    transfer:
        current_task      = &task;
        task.transferring = false;
        task.current.resume();
        DEBUG("task done task={} done={} zombie={}", (void*)&task, task.handle.done(), task.zombie);
        if(task.handle.done() || task.zombie || task.exiting) {
            remove_task(task);
        } else if(task.transferring) {
            // co_await or co_return between coroutines of this task
            // done here instead of symmetric transfer, since it can overflow the stack
            // when the compiler fails to make it a tail call (e.g. -O0, sanitizers)
            goto transfer;
        } else if(task.wait_kind == WaitKind::Running && task.first_child == nullptr) {
            // yielded
            enqueue(task);
        }
    }
    current_task = &root;
}

template <CoHandleLike CoHandle>
inline auto Runner::push_task(const bool independent, const bool transfer_handle, CoHandle& handle, TaskHandle* const user_handle) -> bool {
    return push_task(independent ? root : *current_task, transfer_handle, handle, user_handle);
}

template <CoHandleLike CoHandle>
inline auto Runner::push_task(Task& parent, const bool transfer_handle, CoHandle& handle, TaskHandle* const user_handle) -> bool {
    if(handle == nullptr) {
        return false;
    }
    const auto task_ptr = allocate_task();
    if(task_ptr == nullptr) {
        return false;
    }
    handle.promise().runner = this;

    // transfer cohandle to runner if independent
    // since child task may live longer than this generator
    auto& task        = *task_ptr;
    task.handle       = handle;
    task.current      = handle;
    task.user_handle  = user_handle;
    task.handle_owned = transfer_handle;
    link_child(parent, task);

    if(transfer_handle) {
        handle = nullptr;
    }
    enqueue(task);
    if(user_handle != nullptr) {
        *user_handle = TaskHandle{.task = &task, .runner = this, .destroyed = false};
    }

    DEBUG("new task pushed task={} handle={} current={}", (void*)&task, task.handle.address(), (void*)current_task);
    return true;
}

template <CoGeneratorLike Generator>
auto Runner::push_task(Generator generator, TaskHandle* const user_handle) -> bool {
    return push_task(true, true, generator.handle, user_handle);
}

template <CoGeneratorLike Generator>
auto Runner::push_dependent_task(Generator generator) -> bool {
    return push_task(false, true, generator.handle, nullptr);
}

inline auto Runner::detach_waits(Task& task) -> void {
    // prevent the task from being resumed by events
    timer_disarm(task);
    switch(task.wait_kind) {
    case WaitKind::Running:
        if(task.queued) {
            // called from cancel_task
            // we have to prevent the target task from being resumed
            unlink_ready(task);
        }
        break;
    case WaitKind::Timer:
        break;
    case WaitKind::SingleEvent: {
        auto& waiter = ((SingleEvent*)task.wait_object)->waiter;
        ASSERT(waiter == &task, "task={}", (void*)&task);
        waiter = nullptr;
    } break;
    case WaitKind::MultiEvent: {
        auto& event = *(MultiEvent*)task.wait_object;
        impl::wait_list_remove(event.waiters_head, event.waiters_tail, task);
    } break;
    case WaitKind::Ext:
        ext_unlink(task);
#if defined(COOP_FREESTANDING)
        ((ExtAWaiter*)task.wait_object)->event->waiter = nullptr;
#endif
        break;
    }
}

inline auto Runner::advance_exit(Task& task) -> void {
    // called when the exiting task has no children
    impl::destroy(impl::exchange(task.running_hook, nullptr));
    if(task.exit_hooks != nullptr) {
        const auto hook   = impl::exchange(task.exit_hooks, task.exit_hooks->next);
        task.running_hook = hook;
        TRACE("starting exit hook task={} hook={}", (void*)&task, (void*)hook);
        ASSERT(hook->start(*this, task), "failed to start exit hook");
        return;
    }
    // all hooks finished
    TRACE("exit hooks finished task={}", (void*)&task);
    task.exiting = false;
    remove_task(task);
}

inline auto Runner::add_exit_hook(ExitHook* const hook) -> void {
    TRACE("add exit hook task={} hook={}", (void*)current_task, (void*)hook);
    ASSERT(current_task != &root);
    hook->next               = current_task->exit_hooks;
    current_task->exit_hooks = hook;
}

inline auto Runner::destroy_task(Task& task) -> bool {
    TRACE("destroy task={} handle={}", (void*)&task, task.handle.address());
    if(task.exiting || task.destroying) {
        // exit hooks are not cancellable, the task is removed after they finished
        // or, destructors in the frame being destroyed cancelled an ancestor of it
        return false;
    }
    // destroy recursively
    for(auto child = task.first_child; child != nullptr;) {
        const auto destroyed = destroy_task(*child);
        // read next after destroy_task(), since destructors may remove other tasks
        const auto next = child->next_sibling;
        if(destroyed) {
            unlink_child(*child);
            free_task(child);
        }
        child = next;
    }
    if(task.exit_hooks != nullptr) {
        // run the exit hooks before destroying the frame
        // the user handle stays attached, so that join() waits for the hooks
        detach_waits(task);
        task.wait_kind   = WaitKind::Running;
        task.wait_object = nullptr;
        task.wait_result = nullptr;
        task.exiting     = true;
        TRACE("exiting task={}", (void*)&task);
        if(task.first_child == nullptr) {
            advance_exit(task);
        }
        // otherwise started by on_child_removed() after the remaining children finished
        return false;
    }
    // detach the user handle now even if the task becomes a zombie,
    // since the user may release the handle as soon as cancel() returns
    if(task.user_handle != nullptr) {
        task.user_handle->task      = nullptr;
        task.user_handle->destroyed = true;
        task.user_handle            = nullptr;
    }
    if(task.first_child != nullptr) {
        // cannot destroy it for now, since some children are exiting
        // it is never resumed by the scheduler again, and removed when the children finished
        task.zombie = true;
        TRACE("zombified task={}", (void*)&task);
        return false;
    }
    TRACE("performing destroy task={}", (void*)&task);

    detach_waits(task);

    if(task.handle_owned) {
        // destructors in the frame may cancel other tasks, including ancestors of this task
        task.destroying = true;
        task.handle.destroy();
    }

    return true;
}

inline auto Runner::remove_task(Task& task) -> bool {
    if(destroy_task(task)) {
        auto& parent = *task.parent;
        unlink_child(task);
        free_task(&task);
        on_child_removed(parent);
    }
    return true;
}

inline auto Runner::cancel_task(TaskHandle& handle) -> bool {
    TRACE("cancel caller={} target={}", (void*)current_task, (void*)handle.task);
    if(handle.task == nullptr || handle.destroyed) {
        return true;
    }

    return remove_task(*handle.task);
}

inline auto Runner::join(TaskHandle& handle) -> void {
    TRACE("join task={} child={}", (void*)current_task, (void*)handle.task);
    if(handle.task == nullptr) {
        return;
    }

    auto& child = *handle.task;
    ASSERT(child.parent == &root, "task {} tried steal child task {} from another task {}", (void*)current_task, (void*)handle.task, (void*)handle.task->parent);

    // transfer task object
    unlink_child(child);
    link_child(*current_task, child);
}

inline auto Runner::wait_with_timeout(const WaitKind kind, void* const object, bool* const result, const uint64_t timeout) -> void {
    auto& task       = *current_task;
    task.wait_kind   = kind;
    task.wait_object = object;
    task.wait_result = result;
    if(const auto deadline = impl::timeout_to_deadline(timeout); deadline != time_infinite) {
        timer_arm(task, deadline);
    }
}

inline auto Runner::delay(const uint64_t duration) -> void {
    TRACE("delay task={} duration={}", (void*)current_task, duration);
    wait_with_timeout(WaitKind::Timer, nullptr, nullptr, duration);
}

inline auto Runner::event_wait(SingleEvent& event, bool* const result, const uint64_t timeout) -> void {
    TRACE("event_wait(single) task={} event={}", (void*)current_task, (void*)&event);
    wait_with_timeout(WaitKind::SingleEvent, &event, result, timeout);
    event.waiter = current_task;
}

inline auto Runner::event_notify(SingleEvent& event) -> void {
    TRACE("event_notify(single) task={} event={} event.waiter={}", (void*)current_task, (void*)&event, (void*)event.waiter);
    auto& task = *event.waiter;
    ASSERT(task.wait_kind == WaitKind::SingleEvent, "task={} kind={}", (void*)&task, int(task.wait_kind));
    event.waiter = nullptr;
    timer_disarm(task);
    if(task.wait_result != nullptr) {
        *task.wait_result = true;
    }
    wake(task);
}

inline auto Runner::event_wait(MultiEvent& event, bool* const result, const uint64_t timeout) -> void {
    TRACE("event_wait(multi) task={} event={}", (void*)current_task, (void*)&event);
    wait_with_timeout(WaitKind::MultiEvent, &event, result, timeout);
    impl::wait_list_append(event.waiters_head, event.waiters_tail, *current_task);
}

inline auto Runner::event_notify(MultiEvent& event, size_t n) -> void {
    TRACE("event_notify(multi) task={} event={} n={}", (void*)current_task, (void*)&event, n);
    for(auto i = 0uz; (n == 0 || i < n) && event.waiters_head != nullptr; i += 1) {
        auto& task = *event.waiters_head;
        TRACE("  target {}", (void*)&task);
        ASSERT(task.wait_kind == WaitKind::MultiEvent, "task={} kind={}", (void*)&task, int(task.wait_kind));
        impl::wait_list_remove(event.waiters_head, event.waiters_tail, task);
        timer_disarm(task);
        if(task.wait_result != nullptr) {
            *task.wait_result = true;
        }
        wake(task);
    }
}

inline auto Runner::ext_wait(ExtWaiter& waiter, const uint64_t timeout) -> void {
    TRACE("ext_wait task={} waiter={}", (void*)current_task, (void*)&waiter);
    wait_with_timeout(WaitKind::Ext, &waiter, &waiter.ok, timeout);
    ext_link(*current_task);
}

inline auto Runner::run() -> bool {
    ASSERT(current_task == &root, "Runner::run() cannot be nested");
    DEBUG("starting mainloop");

loop:
    if(root.first_child == nullptr) {
        DEBUG("mainloop finished");
        return true;
    }

    if(ready_count != 0) {
        run_tasks();
        if(timer_root != nullptr) {
            process_timers();
        }
        if(ext_count != 0) {
            // do not block since some tasks may be runnable, but still check external events
            // so that tasks waiting for them are not starved by busy tasks
            process_ext(false, 0);
        }
        goto loop;
    }

    // nothing to run, wait for timers or external events
    const auto deadline = process_timers();
    if(ready_count != 0) {
        goto loop;
    }
    if(deadline == time_infinite && ext_count == 0) {
        DEBUG("deadlock, no task can be resumed");
        return false;
    }
    process_ext(true, deadline);
    goto loop;
}

inline Runner::~Runner() {
    // coroutines of remaining tasks are not destroyed, same as before
    free_tree(root);
    while(free_tasks != nullptr) {
        impl::destroy(impl::exchange(free_tasks, free_tasks->next_sibling));
    }
}
} // namespace coop

#include "assert-undef.hpp"
