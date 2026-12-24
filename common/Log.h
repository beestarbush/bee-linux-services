#pragma once

#include "Time.h"

#include <iostream>
#include <string>

namespace bee::common
{

inline void logInfo(const char* service, const std::string& message)
{
    std::cout << "{\"level\":\"info\",\"service\":\"" << service << "\",\"ts\":" << nowUnixSeconds()
              << ",\"msg\":\"" << message << "\"}\n";
    std::cout.flush();
}

inline void logWarn(const char* service, const std::string& message)
{
    std::cerr << "{\"level\":\"warn\",\"service\":\"" << service << "\",\"ts\":" << nowUnixSeconds()
              << ",\"msg\":\"" << message << "\"}\n";
}

} // namespace bee::common
