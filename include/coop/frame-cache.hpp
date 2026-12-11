#pragma once
#include "impl/alloc.hpp"

// per-thread cache of coroutine frames
// define COOP_NO_FRAME_CACHE to allocate every frame with the global operator new
#if !defined(COOP_NO_FRAME_CACHE)
#if defined(__SANITIZE_ADDRESS__)
#define COOP_NO_FRAME_CACHE // keep use-after-free of frames detectable
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define COOP_NO_FRAME_CACHE
#endif
#endif
#endif

#if !defined(COOP_NO_FRAME_CACHE)
#include <array>
#include <new>

namespace coop::impl {
// trivially destructible to avoid tls init checks on every access
struct FrameCache {
    static constexpr auto granularity = size_t(64);
    static constexpr auto classes     = size_t(32); // up to 2048 bytes
    static constexpr auto max_cached  = size_t(64); // per class, bounds memory moved between threads

    struct Node {
        Node* next;
    };

    std::array<Node*, classes>  heads  = {};
    std::array<size_t, classes> counts = {};
    // max cached nodes per class
    // 0 until frame_cache_releaser is registered, and after the thread started exiting
    size_t limit  = 0;
    bool   closed = false; // thread is exiting, do not cache anymore

    static auto class_of(const size_t size) -> size_t {
        return (size - 1) / granularity;
    }

    auto allocate(size_t size) -> void*;
    auto deallocate(void* ptr, size_t size) -> void;
    auto deallocate_slow(void* ptr, size_t c) -> void;
    auto push(void* ptr, size_t c) -> void;
    auto release() -> void;
};

inline thread_local constinit auto frame_cache = FrameCache();

// releases frame_cache on thread exit
// touched only once per thread, so that the fast path does not pay for tls init
struct FrameCacheReleaser {
    bool armed = false;

    ~FrameCacheReleaser() {
        frame_cache.release();
    }
};

inline thread_local auto frame_cache_releaser = FrameCacheReleaser();

inline auto FrameCache::allocate(const size_t size) -> void* {
    const auto c = class_of(size);
    if(c >= classes) {
        return ::operator new(size, std::nothrow);
    }
    if(const auto node = heads[c]; node != nullptr) {
        heads[c] = node->next;
        counts[c] -= 1;
        return node;
    }
    return ::operator new((c + 1) * granularity, std::nothrow);
}

inline auto FrameCache::deallocate(void* const ptr, const size_t size) -> void {
    const auto c = class_of(size);
    if(c >= classes) {
        ::operator delete(ptr, size);
        return;
    }
    if(counts[c] >= limit) {
        deallocate_slow(ptr, c);
        return;
    }
    push(ptr, c);
}

inline auto FrameCache::push(void* const ptr, const size_t c) -> void {
    const auto node = static_cast<Node*>(ptr);
    node->next      = heads[c];
    heads[c]        = node;
    counts[c] += 1;
}

inline auto FrameCache::deallocate_slow(void* const ptr, const size_t c) -> void {
    if(limit == 0 && !closed) {
        // first deallocation in this thread
        frame_cache_releaser.armed = true; // constructs the releaser
        limit                      = max_cached;
        push(ptr, c);
        return;
    }
    ::operator delete(ptr, (c + 1) * granularity);
}

inline auto FrameCache::release() -> void {
    closed = true;
    limit  = 0;
    for(auto c = 0uz; c < classes; c += 1) {
        for(auto node = heads[c]; node != nullptr;) {
            const auto next = node->next;
            ::operator delete(node, (c + 1) * granularity);
            node = next;
        }
        heads[c]  = nullptr;
        counts[c] = 0;
    }
}

inline auto allocate_frame(const size_t size) -> void* {
    return frame_cache.allocate(size);
}

inline auto deallocate_frame(void* const ptr, const size_t size) -> void {
    frame_cache.deallocate(ptr, size);
}
} // namespace coop::impl
#else
namespace coop::impl {
inline auto allocate_frame(const size_t size) -> void* {
    return allocate(size);
}

inline auto deallocate_frame(void* const ptr, size_t /*size*/) -> void {
    deallocate(ptr);
}
} // namespace coop::impl
#endif
