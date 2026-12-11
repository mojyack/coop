#include "assert.hpp"

#if !defined(COOP_FREESTANDING)
#include <exception>
#include <print>
#endif

#pragma push_macro("PRINT")
#pragma push_macro("DEBUG")
#pragma push_macro("TRACE")
#pragma push_macro("PANIC")
#pragma push_macro("ASSERT")
#pragma push_macro("COOP_STRINGIFY")
#pragma push_macro("COOP_TOSTRING")

#undef COOP_STRINGIFY
#define COOP_STRINGIFY(n) #n
#undef COOP_TOSTRING
#define COOP_TOSTRING(n) COOP_STRINGIFY(n)

#if defined(COOP_FREESTANDING)
#undef PRINT
#define PRINT(...)

#undef DEBUG
#define DEBUG(...)

#undef TRACE
#define TRACE(...)

#undef PANIC
#define PANIC(...) ::coop::impl::panic(__FILE__ ":" COOP_TOSTRING(__LINE__));
#else
// PRINT
#undef PRINT
#define PRINT(...)                                                 \
    {                                                              \
        std::print("{}:{} ", format_filename(__FILE__), __LINE__); \
        std::println(__VA_ARGS__);                                 \
    }

// DEBUG
#undef DEBUG
#if defined(COOP_DEBUG) || defined(COOP_TRACE)
#define DEBUG(...) PRINT(__VA_ARGS__)
#else
#define DEBUG(...)
#endif

// TRACE
#undef TRACE
#if defined(COOP_TRACE)
#define TRACE(...) PRINT(__VA_ARGS__)
#else
#define TRACE(...)
#endif

#undef PANIC
#define PANIC(...)                                                                     \
    {                                                                                  \
        std::print(stderr, "panicked at {}:{} ", format_filename(__FILE__), __LINE__); \
        std::println(stderr, __VA_ARGS__);                                             \
        std::terminate();                                                              \
    }
#endif

#undef ASSERT
#define ASSERT(cond, ...)                                      \
    if(!(cond)) {                                              \
        PANIC("assertion failed" __VA_OPT__(" ") __VA_ARGS__); \
    }
