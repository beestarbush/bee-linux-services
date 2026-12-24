#pragma once

#include <sdbus-c++/sdbus-c++.h>

#include <string>

namespace bee::common
{

[[noreturn]] inline void failInvalidArgument(const std::string& detail)
{
    throw sdbus::Error(sdbus::Error::Name{"org.bee.Error.InvalidArgument"}, detail);
}

[[noreturn]] inline void failNotFound(const std::string& detail)
{
    throw sdbus::Error(sdbus::Error::Name{"org.bee.Error.NotFound"}, detail);
}

[[noreturn]] inline void failConflict(const std::string& detail)
{
    throw sdbus::Error(sdbus::Error::Name{"org.bee.Error.Conflict"}, detail);
}

[[noreturn]] inline void failBusy(const std::string& detail)
{
    throw sdbus::Error(sdbus::Error::Name{"org.bee.Error.Busy"}, detail);
}

[[noreturn]] inline void failPermissionDenied(const std::string& detail)
{
    throw sdbus::Error(sdbus::Error::Name{"org.bee.Error.PermissionDenied"}, detail);
}

[[noreturn]] inline void failUnavailable(const std::string& detail)
{
    throw sdbus::Error(sdbus::Error::Name{"org.bee.Error.Unavailable"}, detail);
}

[[noreturn]] inline void failInternal(const std::string& detail)
{
    throw sdbus::Error(sdbus::Error::Name{"org.bee.Error.Internal"}, detail);
}

} // namespace bee::common
