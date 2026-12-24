#pragma once

#include <sdbus-c++/sdbus-c++.h>

#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <string>

namespace bee::sensors
{

struct Config
{
    std::filesystem::path iioDirectory;
    std::filesystem::path ambientFile;
    std::string bus = "system";
    std::uint64_t maxAgeSeconds = 15;
};

class Service
{
  public:
    explicit Service(Config config);

    void registerInterfaces(sdbus::IObject& object);

  private:
    struct ChannelState
    {
        std::string name;
        std::string unit;
        std::string kind;
        double value = std::numeric_limits<double>::quiet_NaN();
        std::string quality = "error";
        std::uint64_t lastSuccess = 0;
        std::uint64_t sampleId = 0;
    };

    void markError(ChannelState& channel, sdbus::IObject* object);
    void updateOk(ChannelState& channel, double newValue, std::uint64_t ts, std::uint64_t sampleId, sdbus::IObject* object);
    void refreshAll(sdbus::IObject* object);

    Config config_;
    std::uint64_t startedAt_;
    std::uint64_t nextSampleId_ = 0;
    std::map<std::string, ChannelState> channels_;
};

} // namespace bee::sensors
