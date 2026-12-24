#include <sdbus-c++/sdbus-c++.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace
{

constexpr auto serviceName = "org.bee.Backlight";
constexpr auto objectPath = "/org/bee/Backlight";
constexpr auto serviceInterface = "org.bee.Service";
constexpr auto controlInterface = "org.bee.Backlight.Control";
constexpr auto statusInterface = "org.bee.Backlight.Status";

int assertions = 0;

void check(bool condition, const std::string& description)
{
    ++assertions;
    if (!condition) {
        throw std::runtime_error("assertion failed: " + description);
    }
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc != 2) {
            throw std::runtime_error("expected fake sysfs dir");
        }
        const std::filesystem::path sysfsDir = argv[1];

        std::mutex mutex;
        std::condition_variable cv;
        bool gotSignal = false;
        std::uint8_t signalValue = 0;

        auto proxy = sdbus::createProxy(sdbus::createSessionBusConnection(),
                                        sdbus::ServiceName{serviceName},
                                        sdbus::ObjectPath{objectPath});
        proxy->registerSignalHandler(
            sdbus::InterfaceName{statusInterface},
            sdbus::SignalName{"BrightnessChanged"},
            [&](sdbus::Signal signal) {
                std::uint8_t pct = 0;
                signal >> pct;
                std::lock_guard lock(mutex);
                signalValue = pct;
                gotSignal = true;
                cv.notify_one();
            });

        std::tuple<std::string, std::string> info;
        proxy->callMethod("Info").onInterface(serviceInterface).storeResultsTo(info);
        check(std::get<0>(info) == "backlight" && std::get<1>(info).starts_with("0.0.0-"), "Info matches");

        std::uint8_t applied = 0;
        proxy->callMethod("SetBrightness").onInterface(controlInterface).withArguments(std::uint8_t{50}).storeResultsTo(applied);
        check(applied == 50, "SetBrightness returns applied percent");

        {
            std::unique_lock lock(mutex);
            check(cv.wait_for(lock, std::chrono::seconds(2), [&] {
                return gotSignal;
            }),
                  "BrightnessChanged signal arrives");
            check(signalValue == 50, "BrightnessChanged carries 50");
        }

        // max_brightness is 31 (matching Pi PWM_MAX); 50% maps to round(15.5) = 16.
        std::ifstream rawIn(sysfsDir / "brightness");
        int raw = -1;
        rawIn >> raw;
        check(raw == 16, "50% maps to raw 16 for max_brightness=31");

        std::uint8_t current = 0;
        proxy->callMethod("GetBrightness").onInterface(statusInterface).storeResultsTo(current);
        check(current == 52, "GetBrightness maps raw 16/31 back to 52%");

        bool rejected = false;
        try {
            proxy->callMethod("SetBrightness").onInterface(controlInterface).withArguments(std::uint8_t{101}).storeResultsTo(applied);
        } catch (const sdbus::Error& error) {
            rejected = error.getName() == "org.bee.Error.InvalidArgument";
        }
        check(rejected, "brightness > 100 is rejected");

        std::cout << assertions << " backlight service assertions passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
