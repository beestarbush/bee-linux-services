#include <sdbus-c++/sdbus-c++.h>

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

constexpr auto serviceName = "org.bee.Health";
constexpr auto objectPath = "/org/bee/Health";
constexpr auto readInterface = "org.bee.Health.Read";

using WireCheck = sdbus::Struct<std::string, std::string, std::string, std::string, double, std::uint64_t>;

int assertions = 0;

void check(bool condition, const std::string& description)
{
    ++assertions;
    if (!condition) {
        throw std::runtime_error("assertion failed: " + description);
    }
}

void writeTemp(const std::filesystem::path& file, int milliC)
{
    std::ofstream out(file, std::ios::trunc);
    out << milliC << '\n';
}

std::string findCheckStatus(const std::vector<WireCheck>& checks, const std::string& id)
{
    for (const auto& c : checks) {
        if (std::get<0>(c) == id)
            return std::get<1>(c);
    }
    return "";
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc != 2)
            throw std::runtime_error("expected thermal file path");
        const std::filesystem::path thermalFile = argv[1];

        auto proxy = sdbus::createProxy(sdbus::createSessionBusConnection(),
                                        sdbus::ServiceName{serviceName},
                                        sdbus::ObjectPath{objectPath});

        // 1. Normal temperature (50C) + missing optional peer -> cpu-temp ok, optional peer unknown -> overall warn.
        std::tuple<std::string, std::vector<WireCheck>> snap;
        proxy->callMethod("Snapshot").onInterface(readInterface).storeResultsTo(snap);
        check(findCheckStatus(std::get<1>(snap), "cpu-temp") == "ok", "50C is ok");
        check(findCheckStatus(std::get<1>(snap), "peer/optional-sensor") == "unknown",
              "missing optional peer is reported as unknown");
        check(std::get<0>(snap) == "warn", "missing optional peer yields warn, not fail");

        // 2. Cross warning threshold (86C) -> warn.
        writeTemp(thermalFile, 86000);
        snap = {};
        proxy->callMethod("Snapshot").onInterface(readInterface).storeResultsTo(snap);
        check(findCheckStatus(std::get<1>(snap), "cpu-temp") == "warn", "86C triggers warn");

        // 3. Hysteresis: drop to 82C (still above 80C recovery threshold) -> stays warn.
        writeTemp(thermalFile, 82000);
        snap = {};
        proxy->callMethod("Snapshot").onInterface(readInterface).storeResultsTo(snap);
        check(findCheckStatus(std::get<1>(snap), "cpu-temp") == "warn", "82C stays warn due to hysteresis");

        // 4. Drop to 79C (below 80C recovery threshold) -> recovers to ok.
        writeTemp(thermalFile, 79000);
        snap = {};
        proxy->callMethod("Snapshot").onInterface(readInterface).storeResultsTo(snap);
        check(findCheckStatus(std::get<1>(snap), "cpu-temp") == "ok", "79C recovers to ok");

        // 5. Facts returns hostname and non-empty OS/build metadata.
        std::tuple<std::string, std::string, std::string, std::uint64_t> facts;
        proxy->callMethod("Facts").onInterface(readInterface).storeResultsTo(facts);
        check(std::get<0>(facts) == "bee-linux" && !std::get<2>(facts).empty(), "Facts populated");

        // 6. RunSelfTest on missing optional peer returns bounded unknown result instead of hanging.
        std::vector<sdbus::Struct<std::string, std::string, std::string>> st;
        proxy->callMethod("RunSelfTest").onInterface(readInterface).withArguments(std::vector<std::string>{"optional-sensor"}).storeResultsTo(st);
        check(st.size() == 1 && std::get<1>(st[0]) == "unknown", "RunSelfTest reports missing peer as unknown");

        std::cout << assertions << " health service assertions passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
