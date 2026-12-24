#include <sdbus-c++/sdbus-c++.h>

#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace
{

constexpr auto serviceName = "org.bee.Notification";
constexpr auto objectPath = "/org/bee/Notification";
constexpr auto postInterface = "org.bee.Notification.Post";
constexpr auto readInterface = "org.bee.Notification.Read";
constexpr auto manageInterface = "org.bee.Notification.Manage";

using WireItem = sdbus::Struct<std::uint32_t, std::string, std::string, std::string, std::string, std::string, bool, bool, bool, std::uint32_t, std::uint64_t>;
using Options = std::map<std::string, sdbus::Variant>;

int assertions = 0;

void check(bool condition, const std::string& description)
{
    ++assertions;
    if (!condition) {
        throw std::runtime_error("assertion failed: " + description);
    }
}

template <typename Fn>
void expectError(Fn fn, const std::string& expected, const std::string& desc)
{
    try {
        fn();
    } catch (const sdbus::Error& error) {
        check(error.getName() == expected, desc + " (got " + std::string(error.getName()) + ")");
        return;
    }
    check(false, desc + " should fail");
}

} // namespace

int main(int argc, char** argv)
{
    try {
        const bool afterRestart = (argc == 2 && std::string(argv[1]) == "--after-restart");
        auto proxy = sdbus::createProxy(sdbus::createSessionBusConnection(),
                                        sdbus::ServiceName{serviceName},
                                        sdbus::ObjectPath{objectPath});

        if (afterRestart) {
            std::vector<WireItem> items;
            proxy->callMethod("List").onInterface(readInterface).withArguments(Options{{"source", sdbus::Variant(std::string("health"))}}).storeResultsTo(items);
            check(items.size() == 2, "both resolved and recurrent persistent incidents survived restart");
            check(std::get<5>(items[0]) == "resolved" && std::get<9>(items[0]) == 2,
                  "first incident retained resolved state and count=2");
            check(std::get<5>(items[1]) == "open" && std::get<9>(items[1]) == 1,
                  "second recurrent incident remained open after restart");
            std::cout << assertions << " post-restart notification assertions passed\n";
            return 0;
        }

        // 1. Post a persistent incident with dedup_key.
        const Options incidentOpts{
            {"persistent", sdbus::Variant(true)},
            {"incident", sdbus::Variant(true)},
            {"dedup_key", sdbus::Variant(std::string("cpu-temp"))},
        };
        std::uint32_t id1 = 0;
        proxy->callMethod("Post").onInterface(postInterface).withArguments(std::string("health"), std::string("warning"), std::string("CPU hot"), std::string("86C"), incidentOpts).storeResultsTo(id1);
        check(id1 == 1, "first incident gets id 1");

        // 2. Repeated post with same (source, dedup_key) updates the same incident and increments count.
        std::uint32_t idDup = 0;
        proxy->callMethod("Post").onInterface(postInterface).withArguments(std::string("health"), std::string("warning"), std::string("CPU hot"), std::string("87C"), incidentOpts).storeResultsTo(idDup);
        check(idDup == id1, "duplicate incident updates existing item");

        WireItem item;
        proxy->callMethod("Get").onInterface(readInterface).withArguments(id1).storeResultsTo(item);
        check(std::get<9>(item) == 2 && std::get<5>(item) == "open", "count incremented to 2 and still open");

        // 3. Acknowledge & Dismiss do NOT resolve the incident.
        proxy->callMethod("Acknowledge").onInterface(manageInterface).withArguments(id1);
        proxy->callMethod("Dismiss").onInterface(manageInterface).withArguments(id1);
        proxy->callMethod("Get").onInterface(readInterface).withArguments(id1).storeResultsTo(item);
        check(std::get<7>(item) && std::get<8>(item) && std::get<5>(item) == "open",
              "Acknowledge and Dismiss keep incident open");

        // 4. Resolve closes the incident; subsequent post with same dedup_key opens a NEW incident!
        proxy->callMethod("Resolve").onInterface(manageInterface).withArguments(id1);
        std::uint32_t id2 = 0;
        proxy->callMethod("Post").onInterface(postInterface).withArguments(std::string("health"), std::string("warning"), std::string("CPU hot again"), std::string("86C"), incidentOpts).storeResultsTo(id2);
        check(id2 != id1, "recurrence after Resolve starts a new incident");

        // 5. Unknown option rejected.
        expectError([&] {
            std::uint32_t dummy = 0;
            proxy->callMethod("Post").onInterface(postInterface).withArguments(std::string("health"), std::string("info"), std::string("t"), std::string("b"), Options{{"bogus", sdbus::Variant(true)}}).storeResultsTo(dummy);
        },
                    "org.bee.Error.InvalidArgument",
                    "unknown option rejected");

        // 6. Unauthorized source rejected by per-source UID ACL.
        expectError([&] {
            std::uint32_t dummy = 0;
            proxy->callMethod("Post").onInterface(postInterface).withArguments(std::string("restricted"), std::string("info"), std::string("t"), std::string("b"), Options{}).storeResultsTo(dummy);
        },
                    "org.bee.Error.PermissionDenied",
                    "unauthorized source rejected");

        std::cout << assertions << " notification service assertions passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
