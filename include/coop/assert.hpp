// warning: this file is not intended to be used by users
// include this file twice to avoid leaking macros to users
#pragma once
#include "impl/base.hpp"

#if defined(COOP_FREESTANDING)
#include <noxx/platform.hpp>

namespace coop::impl {
[[noreturn]] inline auto panic(const char* const location) -> void {
    noxx::console_out("coop: panicked at ");
    noxx::console_out(location);
    noxx::console_out("\n");
    __builtin_trap();
}
} // namespace coop::impl
#else
#include <string_view>

namespace coop {
inline auto format_filename(const std::string_view filename) -> std::string_view {
    if(const auto p = filename.rfind('/'); p != filename.npos) {
        return filename.substr(p + 1);
    } else {
        return filename;
    }
}
} // namespace coop
#endif
