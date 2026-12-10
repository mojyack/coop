#pragma once
#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

#include "io-pre.hpp"
#include "multi-event-pre.hpp"
#include "promise-pre.hpp"
#include "runner-pre.hpp"
#include "single-event-pre.hpp"
#include "task-handle-pre.hpp"

#include "assert-def.hpp"

namespace coop {
namespace impl {
inline auto revents_to_io_result(const short revents) -> IOWaitResult {
    return IOWaitResult{
        .read  = bool(revents & POLLIN),
        .write = bool(revents & POLLOUT),
        .error = bool(revents & (POLLHUP | POLLERR | POLLNVAL)),
    };
}
} // namespace impl

inline auto Runner::dump_task_tree(const Task& task, int depth) -> void {
    const auto indent = std::string(depth, ' ');
    std::println("{}- task={} parent={} suspend={} obj={} zombie={}", indent, (void*)&task, (void*)task.parent, task.suspend_reason.index(), task.objective_of, task.zombie);
    for(auto child = task.first_child; child != nullptr; child = child->next_sibling) {
        dump_task_tree(*child, depth + 2);
    }
}

inline auto Runner::allocate_task() -> Task* {
#if defined(COOP_NO_TASK_POOL)
    return new Task();
#else
    if(free_tasks == nullptr) {
        return new Task();
    }
    const auto task = std::exchange(free_tasks, free_tasks->next_sibling);
    free_task_count -= 1;
    *task = Task();
    return task;
#endif
}

inline auto Runner::free_task(Task* const task) -> void {
#if defined(COOP_NO_TASK_POOL)
    delete task;
#else
    if(free_task_count >= max_free_tasks) {
        delete task;
        return;
    }
    task->next_sibling = std::exchange(free_tasks, task);
    free_task_count += 1;
#endif
}

inline auto Runner::free_tree(Task& task) -> void {
    for(auto child = task.first_child; child != nullptr;) {
        const auto next = child->next_sibling;
        free_tree(*child);
        while(child->exit_hooks != nullptr) {
            delete std::exchange(child->exit_hooks, child->exit_hooks->next);
        }
        delete child->running_hook;
        delete child;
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
    task.suspend_reason.emplace<Running>();
    if(task.exiting) {
        // suspended again after it cancelled itself, never resume it
        return;
    }
    // tasks with children are resumed after all children finished
    if(task.first_child == nullptr) {
        enqueue(task);
    }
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
        // a zombie in Runner::await or the running one is removed by Runner::await's caller or run_tasks
        if(parent.suspend_reason.index() != by_awaiting_index && &parent != current_task) {
            remove_task(parent);
        }
        return;
    }
    if(parent.suspend_reason.index() == running_index) {
        enqueue(parent);
    }
}

inline auto Runner::timer_less(const size_t a, const size_t b) const -> bool {
    const auto& ta = std::get<by_timer_index>(timers[a]->suspend_reason);
    const auto& tb = std::get<by_timer_index>(timers[b]->suspend_reason);
    return ta.suspend_until != tb.suspend_until ? ta.suspend_until < tb.suspend_until : ta.seq < tb.seq;
}

inline auto Runner::timer_swap(const size_t a, const size_t b) -> void {
    std::swap(timers[a], timers[b]);
    std::get<by_timer_index>(timers[a]->suspend_reason).index = a;
    std::get<by_timer_index>(timers[b]->suspend_reason).index = b;
}

inline auto Runner::timer_sift_up(size_t i) -> void {
    while(i > 0) {
        const auto parent = (i - 1) / 2;
        if(!timer_less(i, parent)) {
            break;
        }
        timer_swap(i, parent);
        i = parent;
    }
}

inline auto Runner::timer_sift_down(size_t i) -> void {
    while(true) {
        const auto left  = i * 2 + 1;
        const auto right = left + 1;
        auto       min   = i;
        if(left < timers.size() && timer_less(left, min)) {
            min = left;
        }
        if(right < timers.size() && timer_less(right, min)) {
            min = right;
        }
        if(min == i) {
            break;
        }
        timer_swap(i, min);
        i = min;
    }
}

inline auto Runner::timer_push(Task& task) -> void {
    const auto index                                    = timers.size();
    std::get<by_timer_index>(task.suspend_reason).index = index;
    timers.push_back(&task);
    timer_sift_up(index);
}

inline auto Runner::timer_remove(Task& task) -> void {
    const auto index = std::get<by_timer_index>(task.suspend_reason).index;
    ASSERT(index < timers.size() && timers[index] == &task, "task={}", (void*)&task);
    const auto last = timers.size() - 1;
    if(index != last) {
        timer_swap(index, last);
    }
    timers.pop_back();
    if(index != last) {
        timer_sift_down(index);
        timer_sift_up(index);
    }
}

inline auto Runner::io_remove(Task& task) -> void {
    const auto index = std::get<by_io_index>(task.suspend_reason).index;
    ASSERT(index < io_tasks.size() && io_tasks[index] == &task, "task={}", (void*)&task);
    if(index != io_tasks.size() - 1) {
        io_tasks[index]                                              = io_tasks.back();
        std::get<by_io_index>(io_tasks[index]->suspend_reason).index = index;
    }
    io_tasks.pop_back();
}

inline auto Runner::process_timers() -> sc::duration {
    // wake expired timers and return the time until the next deadline
    const auto now = sc::now();
    while(!timers.empty()) {
        auto&      task  = *timers[0];
        const auto until = std::get<by_timer_index>(task.suspend_reason).suspend_until;
        if(until > now) {
            return until - now;
        }
        timer_remove(task);
        wake(task);
    }
    return sc::duration::max();
}

inline auto Runner::poll_io(const int timeout_ms) -> void {
    pollfds.clear();
    polling_tasks.clear();
    for(const auto task : io_tasks) {
        const auto& io = std::get<by_io_index>(task->suspend_reason);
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
        auto& io   = std::get<by_io_index>(task.suspend_reason);
        *io.result = impl::revents_to_io_result(pollfds[i].revents);
        io_remove(task);
        wake(task);
    }
}

inline auto Runner::run_tasks() -> void {
    // resume at most as many tasks as queued before this call, so that yielding tasks cannot starve timers and io
    // tasks queued during this call can still be resumed in this call, if queued ones are cancelled meanwhile
    const auto orig_loop_count = loop_count;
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
        } else if(task.transferring && orig_loop_count == loop_count) {
            // co_await or co_return between coroutines of this task
            // done here instead of symmetric transfer, since it can overflow the stack
            // when the compiler fails to make it a tail call (e.g. -O0, sanitizers)
            goto transfer;
        } else if(task.suspend_reason.index() == running_index && task.first_child == nullptr) {
            // yielded, or transfer interrupted by another loop
            enqueue(task);
        }
        if(orig_loop_count != loop_count) {
            // run() called inside the handle.resume()
            // this loop is obsolete
            TRACE("interrupted by another loop");
            current_task = &task;
            break;
        }
    }
}

template <CoHandleLike CoHandle>
inline auto Runner::push_task(const bool independent, const bool transfer_handle, CoHandle& handle, TaskHandle* const user_handle, size_t objective_of) -> void {
    push_task(independent ? root : *current_task, transfer_handle, handle, user_handle, objective_of);
}

template <CoHandleLike CoHandle>
inline auto Runner::push_task(Task& parent, const bool transfer_handle, CoHandle& handle, TaskHandle* const user_handle, size_t objective_of) -> void {
    handle.promise().runner = this;

    // transfer cohandle to runner if independent
    // since child task may live longer than this generator
    auto& task        = *allocate_task();
    task.handle       = handle;
    task.current      = handle;
    task.user_handle  = user_handle;
    task.objective_of = objective_of;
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
    // dump_task_tree(root);
}

template <CoGeneratorLike Generator>
auto Runner::push_task(Generator generator, TaskHandle* const user_handle) -> void {
    push_task(true, true, generator.handle, user_handle, 0);
}

template <CoGeneratorLike Generator>
auto Runner::push_dependent_task(Generator generator) -> void {
    push_task(false, true, generator.handle, nullptr, 0);
}

template <CoGeneratorLike Generator>
auto Runner::await(Generator generator) -> decltype(auto) {
    push_task(false, false, generator.handle, nullptr, objective_task_finished.size());
    current_task->suspend_reason.emplace<ByAwaiting>();
    run();
    current_task->suspend_reason.emplace<Running>();
    if constexpr(PromiseWithRetValue<decltype(Generator::handle.promise())>) {
        using Opt = std::optional<std::remove_reference_t<decltype(generator.await_resume())>>;
        return current_task->zombie ? Opt() : Opt(generator.await_resume());
    } else {
        return !current_task->zombie;
    }
}

inline auto Runner::detach_waits(Task& task) -> void {
    // prevent the task from being resumed by events
    switch(task.suspend_reason.index()) {
    case running_index:
        if(task.queued) {
            // called from cancel_task
            // we have to prevent the target task from being resumed
            unlink_ready(task);
        }
        break;
    case by_timer_index:
        timer_remove(task);
        break;
    case by_io_index:
        io_remove(task);
        break;
    case by_single_event_index: {
        auto& event  = std::get<by_single_event_index>(task.suspend_reason);
        auto& waiter = event.event->waiter;
        ASSERT(waiter == &task, "task={}", (void*)&task);
        waiter = nullptr;
    } break;
    case by_multi_event_index: {
        auto& event   = std::get<by_multi_event_index>(task.suspend_reason);
        auto& waiters = event.event->waiters;
        auto  iter    = std::ranges::find(waiters, &task);
        ASSERT(iter != waiters.end(), "task={}", (void*)&task);
        waiters.erase(iter);
    } break;
    }
}

inline auto Runner::advance_exit(Task& task) -> void {
    // called when the exiting task has no children
    delete std::exchange(task.running_hook, nullptr);
    if(task.exit_hooks != nullptr) {
        const auto hook   = std::exchange(task.exit_hooks, task.exit_hooks->next);
        task.running_hook = hook;
        TRACE("starting exit hook task={} hook={}", (void*)&task, (void*)hook);
        hook->start(*this, task);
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
    if(task.exiting) {
        // exit hooks are not cancellable, the task is removed after they finished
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
    if(task.exit_hooks != nullptr && task.suspend_reason.index() != by_awaiting_index) {
        // run the exit hooks before destroying the frame
        // the user handle stays attached, so that join() waits for the hooks
        detach_waits(task);
        task.suspend_reason.emplace<Running>();
        task.exiting = true;
        TRACE("exiting task={}", (void*)&task);
        if(task.first_child == nullptr) {
            advance_exit(task);
        }
        // otherwise started by on_child_removed() after the remaining children finished
        return false;
    }
    if(!objective_task_finished.empty() && !task.zombie /*do not notify twice*/) {
        objective_task_finished[task.objective_of] = true;
    }
    // detach the user handle now even if the task becomes a zombie,
    // since the user may release the handle as soon as cancel() returns
    if(task.user_handle != nullptr) {
        task.user_handle->task      = nullptr;
        task.user_handle->destroyed = true;
        task.user_handle            = nullptr;
    }
    if(task.suspend_reason.index() == by_awaiting_index || task.first_child != nullptr) {
        // cannot destroy it for now
        // it is never resumed by the scheduler again, and removed when the children finished
        task.zombie = true;
        TRACE("zombified task={}", (void*)&task);
        return false;
    }
    TRACE("performing destroy task={}", (void*)&task);

    detach_waits(task);

    if(task.handle_owned) {
        // destroy() might call Runner::await() in destructor
        // but this marks as awaiting only the caller task of this function,
        // as current_task is not updated.
        // mark this task as awaiting to prevent scheduler to pick this up.
        task.suspend_reason.emplace<ByAwaiting>();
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
    // dump_task_tree(root);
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

inline auto Runner::delay(const std::chrono::steady_clock::duration duration) -> void {
    TRACE("delay task={} duratoin={}", (void*)current_task, duration);
    current_task->suspend_reason.emplace<ByTimer>(ByTimer{.suspend_until = sc::now() + duration, .seq = timer_seq, .index = 0});
    timer_seq += 1;
    timer_push(*current_task);
}

inline auto Runner::event_wait(SingleEvent& event) -> void {
    TRACE("event_wait(single) task={} event={}", (void*)current_task, (void*)&event);
    current_task->suspend_reason.emplace<BySingleEvent>(&event);
    event.waiter = current_task;
}

inline auto Runner::event_notify(SingleEvent& event) -> void {
    TRACE("event_notify(single) task={} event={} event.waiter={}", (void*)current_task, (void*)&event, (void*)event.waiter);
    const auto task = event.waiter;
    ASSERT(std::get_if<BySingleEvent>(&task->suspend_reason) != nullptr, "task={} index={}", (void*)task, task->suspend_reason.index());
    event.waiter = nullptr;
    wake(*task);
}

inline auto Runner::event_wait(MultiEvent& event) -> void {
    TRACE("event_wait(multi) task={} event={}", (void*)current_task, (void*)&event);
    current_task->suspend_reason.emplace<ByMultiEvent>(&event);
    event.waiters.push_back(current_task);
}

inline auto Runner::event_notify(MultiEvent& event, size_t n) -> void {
    TRACE("event_notify(multi) task={} event={} n={}", (void*)current_task, (void*)&event, n);
    auto& waiters = event.waiters;
    n             = n == 0 ? waiters.size() : std::min(n, waiters.size());
    for(auto i = 0uz; i < n; i += 1) {
        const auto task = waiters[i];
        TRACE("  target {}", (void*)task);
        ASSERT(task->suspend_reason.index() == by_multi_event_index, "task={} index={}", (void*)task, task->suspend_reason.index());
        wake(*task);
    }
    waiters.erase(waiters.begin(), waiters.begin() + n);
}

inline auto Runner::io_wait(const IOHandle fd, const bool read, const bool write, IOWaitResult& result) -> void {
    TRACE("io_wait task={} fd={} read={} write={}", (void*)current_task, fd, read, write);
    current_task->suspend_reason.emplace<ByIO>(ByIO{.result = &result, .file = fd, .read = read, .write = write, .index = io_tasks.size()});
    io_tasks.push_back(current_task);
}

inline auto Runner::run() -> void {
    const auto orig_current_task = current_task;
    objective_task_finished.push_back(false);
    DEBUG("starting mainloop depth={}", objective_task_finished.size());

loop:
    if(objective_task_finished.size() == 1 ? /*root loop*/ root.first_child == nullptr : /*derived loop*/ objective_task_finished.back()) {
        DEBUG("mainloop finished depth={}", objective_task_finished.size());
        current_task = orig_current_task;
        objective_task_finished.pop_back();
        return;
    }

    loop_count += 1;
    DEBUG("loop {}", loop_count);
    // dump_task_tree(root);

    if(ready_count != 0) {
        run_tasks();
        if(!timers.empty()) {
            process_timers();
        }
        if(!io_tasks.empty()) {
            // do not block since some tasks may be runnable, but still check io
            // so that io-waiting tasks are not starved by busy tasks
            poll_io(0);
        }
        goto loop;
    }

    // nothing to run, wait for timers or io
    const auto sleep = timers.empty() ? sc::duration::max() : process_timers();
    if(ready_count != 0) {
        goto loop;
    }
    if(!io_tasks.empty()) {
        constexpr auto max_ms     = std::chrono::milliseconds(std::numeric_limits<int>::max() - 1);
        const auto     timeout_ms = sleep >= max_ms
                                        ? -1
                                        : int(std::chrono::duration_cast<std::chrono::milliseconds>(sleep).count() + 1 /*+1 to correct rounding error*/);
        poll_io(timeout_ms);
        goto loop;
    }

    DEBUG("sleeping {}", sleep);
    std::this_thread::sleep_for(sleep);
    goto loop;
}

inline Runner::~Runner() {
    // coroutines of remaining tasks are not destroyed, same as before
    free_tree(root);
    while(free_tasks != nullptr) {
        delete std::exchange(free_tasks, free_tasks->next_sibling);
    }
}
} // namespace coop

#include "assert-undef.hpp"
