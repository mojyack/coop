# modes
- hosted (default)   uses the c++ standard library
- freestanding       define COOP_FREESTANDING. no standard library, depends on nolibc++ (`<noxx/...>`).
                     the user implements platform.hpp. thread, io and other os dependent headers are unavailable.

# core
- cohandle      `std::coroutine_handle<>` abstraction
- promise       coroutine promise
- frame-cache   per-thread allocator for coroutine frames (hosted only)
- generator     return value of async functions, which generates promise
- runner        task scheduler
- task-handle   structure for user to control spawned tasks
- exit-hook     async cleanup run by the runner when a task finishes or is cancelled
- platform      functions the user implements in freestanding mode (now_us, idle)
- impl/         mode selection, basic types, utility, coroutine, allocation

# awaitable objects
- multi-event   multiple-waiters event, optionally with timeout
- single-event  single-waiter event, optionally with timeout
- ext-event     event raised by interrupt handlers, checked by available() (freestanding only)
- thread-event  thread-safe event
- io            awaiter which waits for file descriptor read/write, optionally with timeout
- parallel      awaiter which runs multiple tasks in parallel
- thread        awaiter which wraps blocking function
- timer         awaiter which suspends task for specified duration

# utilities
- mutex             acts like regular mutex
- lock-guard        unlocks mutex automatically
- atomic-event      inter-thread synchronizer
- blocker           used to suspend runner in order to manipulate it from another thread
- recursive-blocker blocker but more efficient when multiple threads lock
- select            wait for any one of several tasks to finish
- task-injector     blocker wrapper to add task from another thread and retrieve its result
- assert            error check and print helper
- pipe              pipe abstraction

# notes
- time is in microseconds (uint64_t), coop::time_infinite means no timeout
- fallible operations return bool: Runner::push_task, Runner::run (false on deadlock), co_await on_exit
- co_await on a generator whose frame allocation failed is fatal
- see migration-2.0.md for changes from 1.x and from the re-pico fork
