#include <sdbus-c++/sdbus-c++.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace
{

constexpr auto serviceName = "org.bee.Sensors";
constexpr auto objectPath = "/org/bee/Sensors";
constexpr auto serviceInterface = "org.bee.Service";
constexpr auto readInterface = "org.bee.Sensors.Read";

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
        if (argc != 3) {
            throw std::runtime_error("expected iio dir and ambient file");
        }
        const std::filesystem::path iioDir = argv[1];
        const std::filesystem::path ambientFile = argv[2];

        auto proxy = sdbus::createProxy(sdbus::createSessionBusConnection(),
                                        sdbus::ServiceName{serviceName},
                                        sdbus::ObjectPath{objectPath});

        std::tuple<std::string, std::string> info;
        proxy->callMethod("Info").onInterface(serviceInterface).storeResultsTo(info);
        check(std::get<0>(info) == "sensors" && std::get<1>(info).starts_with("0.0.0-"), "Info matches");

        std::vector<sdbus::Struct<std::string, double, std::string, std::string, std::uint64_t, std::uint64_t>> snap;
        proxy->callMethod("Snapshot").onInterface(readInterface).storeResultsTo(snap);
        check(snap.size() == 4, "Snapshot returns all 4 configured channels");

        // Verify SCD40 scaling: tempRaw=25000, scale=2.67032 -> 25000*2.67032/1000 - 45 = 21.758 C
        std::tuple<double, std::string, std::string, std::uint64_t, std::uint64_t> temp;
        proxy->callMethod("Read").onInterface(readInterface).withArguments(std::string("temperature")).storeResultsTo(temp);
        check(std::get<2>(temp) == "ok" && std::fabs(std::get<0>(temp) - 21.758) < 0.01,
              "SCD40 temperature scaled correctly");

        std::tuple<double, std::string, std::string, std::uint64_t, std::uint64_t> co2;
        proxy->callMethod("Read").onInterface(readInterface).withArguments(std::string("co2")).storeResultsTo(co2);
        check(std::get<2>(co2) == "ok" && std::fabs(std::get<0>(co2) - 612.0) < 0.01,
              "SCD40 CO2 read correctly");

        // Remove ONE SCD40 file -> entire coherent group must be rejected as error (never mixed or zeroed),
        // while independent ambient_lux remains ok!
        std::filesystem::remove(iioDir / "in_humidityrelative_raw");
        snap.clear();
        proxy->callMethod("Snapshot").onInterface(readInterface).storeResultsTo(snap);
        for (const auto& item : snap) {
            const auto& name = std::get<0>(item);
            const double val = std::get<1>(item);
            const auto& quality = std::get<3>(item);
            if (name == "ambient_lux") {
                check(quality == "ok" && std::fabs(val - 340.0) < 0.01,
                      "independent ambient channel stays ok when SCD40 fails");
            }
            else {
                check(quality == "error" && std::isnan(val),
                      "incomplete SCD40 cycle rejects " + name + " without substituting zero");
            }
        }

        // Health should report degraded (some channels ok, some failed).
        std::tuple<std::string, std::string, std::uint64_t> health;
        proxy->callMethod("Health").onInterface(serviceInterface).storeResultsTo(health);
        check(std::get<0>(health) == "degraded", "Health reports degraded on partial sensor failure");

        // Unknown channel returns NotFound.
        bool notFound = false;
        try {
            proxy->callMethod("Read").onInterface(readInterface).withArguments(std::string("nonexistent")).storeResultsTo(temp);
        } catch (const sdbus::Error& error) {
            notFound = error.getName() == "org.bee.Error.NotFound";
        }
        check(notFound, "unknown channel returns NotFound");
        (void)ambientFile;

        std::cout << assertions << " sensors service assertions passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
