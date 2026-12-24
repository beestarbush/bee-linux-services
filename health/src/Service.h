#pragma once

#include <sdbus-c++/sdbus-c++.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace bee::health
{

struct PeerConfig
{
    std::string id;
    std::string busName;
    std::string objectPath;
    bool required = true;
};

struct Config
{
    std::string bus = "system";
    std::filesystem::path thermalFile;
    double warnTempC = 85.0;
    double recoverTempC = 80.0;
    std::vector<PeerConfig> peers;
};

class Service
{
  public:
    Service(sdbus::IConnection& connection, Config config);

    void registerInterfaces(sdbus::IObject& object);

  private:
    struct CheckState
    {
        std::string id;
        std::string status = "unknown";
        std::string detail;
        std::string unit;
        double value = std::numeric_limits<double>::quiet_NaN();
        std::uint64_t since = 0;
    };

    using WireCheck = sdbus::Struct<std::string, std::string, std::string, std::string, double, std::uint64_t>;

    void setCheck(const std::string& id, const std::string& newStatus, const std::string& detail, double value);
    void evaluateThermal();
    void evaluatePeers();
    std::tuple<std::string, std::vector<WireCheck>> snapshot();
    std::tuple<std::string, std::string, std::string, std::uint64_t> facts() const;
    std::vector<sdbus::Struct<std::string, std::string, std::string>> runSelfTest(const std::vector<std::string>& ids);

    sdbus::IConnection& connection_;
    Config config_;
    sdbus::IObject* object_ = nullptr;
    std::uint64_t startedAt_;
    std::chrono::steady_clock::time_point monotonicStart_;
    std::map<std::string, CheckState> checks_;
};

} // namespace bee::health
