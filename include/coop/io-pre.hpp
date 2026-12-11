#pragma once
#include "cohandle.hpp"
#include "impl/base.hpp"

#if defined(_WIN32)
#include <winsock2.h>
#endif

namespace coop {
struct Runner;

#if defined(_WIN32)
using IOHandle = SOCKET;
#else
using IOHandle = int;
#endif

struct IOWaitResult {
    bool read;
    bool write;
    bool error;
    bool timed_out;
};

struct [[nodiscard]] IOAWaiter {
    Runner*      runner;
    IOHandle     file;
    bool         read;
    bool         write;
    uint64_t     timeout;
    bool         ok;
    IOWaitResult result;

    auto await_ready() const -> bool;
    template <CoHandleLike CoHandle>
    auto await_suspend(CoHandle caller_task) -> void;
    auto await_resume() const -> IOWaitResult;
    IOAWaiter(IOHandle file, bool read, bool write, uint64_t timeout_us = time_infinite);
};

using wait_for_file = IOAWaiter;
} // namespace coop
