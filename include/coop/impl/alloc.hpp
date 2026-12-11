#pragma once
#include "base.hpp"
#include "utility.hpp"

#if defined(COOP_FREESTANDING)
#include <noxx/malloc.hpp>
#if defined(NOXX_TEST)
#include <new> // placement new
#endif
#else
#include <new>
#endif

namespace coop::impl {
inline auto allocate(const size_t size) -> void* {
#if defined(COOP_FREESTANDING)
    return noxx::malloc(size);
#else
    return ::operator new(size, std::nothrow);
#endif
}

inline auto deallocate(void* const ptr) -> void {
#if defined(COOP_FREESTANDING)
    noxx::free(ptr);
#else
    ::operator delete(ptr);
#endif
}

template <class T, class... Args>
auto create(Args&&... args) -> T* {
    const auto ptr = allocate(sizeof(T));
    if(ptr == nullptr) {
        return nullptr;
    }
    return new(ptr) T(impl::forward<Args>(args)...);
}

// T must be the most derived type or have a virtual destructor
template <class T>
auto destroy(T* const ptr) -> void {
    if(ptr == nullptr) {
        return;
    }
    ptr->~T();
    deallocate(ptr);
}
} // namespace coop::impl
