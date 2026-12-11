# migrating to coop 2.0

2.0 adds the freestanding mode (merged from the baremetal fork used in re-pico), event timeouts,
and makes allocation failures recoverable. this note lists the changes which need attention.

# return values
- `Runner::push_task()` and `Runner::push_dependent_task()` return `bool`, false if the task or the coroutine frame
  could not be allocated. not `[[nodiscard]]`, existing code compiles as is.
- `Runner::run()` returns `bool`. it returns false on deadlock, when tasks remain but nothing can wake them
  (no runnable task, no timer, no io wait). 1.x slept forever in that case.
- `co_await coop::on_exit(...)` returns `[[nodiscard]] bool`, false if the hook could not be allocated.
  ```
  // 1.x
  co_await coop::on_exit(hook());
  // 2.0
  ensure(co_await coop::on_exit(hook()));
  ```
- `Blocker::start()` returns `bool`.
- `coop::select()` returns the number of the tasks on allocation failure.
- `co_await` on a generator whose frame allocation failed is fatal (panic).
- coop allocates with `new(std::nothrow)` and never throws `std::bad_alloc`.

# time
- time is `uint64_t` microseconds internally. `coop::sleep(std::chrono::duration)` still works,
  `coop::sleep_us()` and `coop::sleep_ms()` are added. `coop::time_infinite` means no timeout.
- `Runner::delay()` takes microseconds.

# events and io
- new: `coop::wait_for_event(event, timeout_us)` for `SingleEvent` and `MultiEvent`, which returns false on timeout.
  `co_await event` works as before.
- new: `coop::wait_for_file(fd, read, write, timeout_us)`. `IOWaitResult` has a new member `timed_out`.
- `MultiEvent::waiters` (`std::vector<Task*>`) is removed. use `MultiEvent::has_waiters()`, or walk the intrusive list
  `waiters_head` / `Task::wait_next`.
- `ThreadEvent::result` is replaced by `ThreadEvent::io`.

# runner internals
code which touches `coop::Task` directly must be updated.
- `Task::suspend_reason` (`std::variant`) and `by_*_index` are replaced by `Task::wait_kind` (`coop::WaitKind`),
  `wait_object` and `wait_result`.
  ```
  // 1.x
  task->suspend_reason.index() == coop::by_io_index
  // 2.0
  task->wait_kind == coop::WaitKind::Ext
  ```
  (found in netprotocol `src/socket/server.cpp`)
- `ByTimer`, `BySingleEvent`, `ByMultiEvent`, `ByIO`, `Running` structs are removed.
- `Runner::io_wait()` is replaced by `Runner::ext_wait(IOAWaiter&, timeout)`.
- event wait functions take a result pointer and a timeout: `event_wait(SingleEvent&, bool* result, uint64_t timeout)`.
- `ExitHook::start()` returns `bool`, false if the hook task could not be pushed.
- timers are an intrusive pairing heap (`Task::heap_*`), `Runner::timers` is removed.
