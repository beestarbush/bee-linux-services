#pragma once

#include "DbusErrors.h"

#include <sdbus-c++/sdbus-c++.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace bee::common
{

constexpr auto kServiceInterface = "org.bee.Service";
constexpr auto kDbusServiceName = "org.freedesktop.DBus";
constexpr auto kDbusObjectPath = "/org/freedesktop/DBus";
constexpr auto kDbusInterface = "org.freedesktop.DBus";

using InfoResult = std::tuple<std::string, std::string>;
using HealthResult = std::tuple<std::string, std::string, std::uint64_t>;
using SelfTestEntry = sdbus::Struct<std::string, std::string, std::string>;

// Registers the mandatory org.bee.Service (Info, Health, SelfTest) interface on any service.
template <typename HealthCallback, typename SelfTestCallback>
void registerCommonInterface(sdbus::IObject& object,
                             std::string serviceName,
                             std::string version,
                             HealthCallback&& healthCallback,
                             SelfTestCallback&& selfTestCallback)
{
    object
        .addVTable(sdbus::registerMethod("Info").implementedAs([name = std::move(serviceName),
                                                                ver = std::move(version)]() {
            return InfoResult{name, ver};
        }),
                   sdbus::registerMethod("Health").implementedAs(
                       std::forward<HealthCallback>(healthCallback)),
                   sdbus::registerMethod("SelfTest")
                       .implementedAs(std::forward<SelfTestCallback>(selfTestCallback)))
        .forInterface(kServiceInterface);
}

// Resolves the Unix UID of the caller currently invoking a D-Bus method on `object`.
inline std::uint32_t queryCallerUid(const sdbus::IObject& object, sdbus::IProxy& dbusProxy)
{
    const auto message = object.getCurrentlyProcessedMessage();
    const char* sender = message.getSender();
    if (!sender || *sender == '\0') {
        failPermissionDenied("missing caller identity");
    }

    std::uint32_t uid = 0;
    dbusProxy.callMethod("GetConnectionUnixUser")
        .onInterface(kDbusInterface)
        .withTimeout(std::chrono::milliseconds(1000))
        .withArguments(std::string(sender))
        .storeResultsTo(uid);
    return uid;
}

} // namespace bee::common
