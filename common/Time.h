#pragma once

#include <chrono>
#include <cstdint>

namespace bee::common
{

inline std::uint64_t nowUnixSeconds()
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(now).count());
}

} // namespace bee::common
