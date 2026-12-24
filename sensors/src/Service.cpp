#include "Service.h"
#include "DbusErrors.h"
#include "DbusHelper.h"
#include "Time.h"
#include "Version.h"

#include <cmath>
#include <fstream>
#include <optional>
#include <tuple>
#include <vector>

namespace bee::sensors
{
namespace
{
constexpr auto kReadInterface = "org.bee.Sensors.Read";

std::optional<double> readDoubleFile(const std::filesystem::path& path)
{
    std::ifstream in(path);
    if (!in) {
        return std::nullopt;
    }

    double val = 0.0;
    in >> val;
    if (!in || !std::isfinite(val)) {
        return std::nullopt;
    }

    return val;
}
} // namespace

Service::Service(Config config)
    : config_(std::move(config)),
      startedAt_(common::nowUnixSeconds())
{
    if (!config_.iioDirectory.empty()) {
        channels_["co2"] = ChannelState{"co2", "ppm", "concentration"};
        channels_["temperature"] = ChannelState{"temperature", "C", "temperature"};
        channels_["humidity"] = ChannelState{"humidity", "%", "humidity"};
    }
    if (!config_.ambientFile.empty()) {
        channels_["ambient_lux"] = ChannelState{"ambient_lux", "lx", "illuminance"};
    }
    refreshAll(nullptr);
}

void Service::registerInterfaces(sdbus::IObject& object)
{
    common::registerCommonInterface(
        object,
        "sensors",
        common::kVersion,
        [this] {
            bool anyOk = false;
            bool anyErr = false;
            for (const auto& [name, channel] : channels_) {
                anyOk |= (channel.quality == "ok");
                anyErr |= (channel.quality != "ok");
            }
            const std::string status = !anyErr ? "ok" : (anyOk ? "degraded" : "failed");
            const std::string detail = anyErr ? "one or more sensor channels unavailable" : "";
            return common::HealthResult{status, detail, startedAt_};
        },
        [this] {
            std::vector<common::SelfTestEntry> results;
            for (const auto& [name, channel] : channels_) {
                results.emplace_back(name, channel.quality == "ok" ? "ok" : "degraded", channel.quality);
            }
            return results;
        });

    object.addVTable(
              sdbus::registerMethod("Channels").withOutputParamNames("channels").implementedAs([this] {
                  std::vector<sdbus::Struct<std::string, std::string, std::string>> out;
                  for (const auto& [name, channel] : channels_)
                      out.emplace_back(channel.name, channel.unit, channel.kind);
                  return out;
              }),
              sdbus::registerMethod("Read")
                  .withInputParamNames("name")
                  .withOutputParamNames("value", "unit", "quality", "last_success", "sample_id")
                  .implementedAs([this, &object](std::string name) {
                      refreshAll(&object);
                      const auto it = channels_.find(name);
                      if (it == channels_.end()) {
                          common::failNotFound("unknown sensor channel: " + name);
                      }
                      const auto& channel = it->second;
                      return std::tuple<double, std::string, std::string, std::uint64_t, std::uint64_t>{
                          channel.value,
                          channel.unit,
                          channel.quality,
                          channel.lastSuccess,
                          channel.sampleId};
                  }),
              sdbus::registerMethod("Snapshot").withOutputParamNames("readings").implementedAs([this, &object] {
                  refreshAll(&object);
                  std::vector<sdbus::Struct<std::string, double, std::string, std::string, std::uint64_t, std::uint64_t>> out;
                  for (const auto& [name, channel] : channels_) {
                      out.emplace_back(channel.name, channel.value, channel.unit, channel.quality, channel.lastSuccess, channel.sampleId);
                  }
                  return out;
              }),
              sdbus::registerSignal("Changed").withParameters<std::string>("name"))
        .forInterface(kReadInterface);
}

void Service::markError(ChannelState& channel, sdbus::IObject* object)
{
    const std::string prevQuality = channel.quality;
    channel.value = std::numeric_limits<double>::quiet_NaN();
    channel.quality = "error";
    if (object && prevQuality != channel.quality) {
        object->emitSignal("Changed").onInterface(kReadInterface).withArguments(channel.name);
    }
}

void Service::updateOk(ChannelState& channel, double newValue, std::uint64_t ts, std::uint64_t sampleId, sdbus::IObject* object)
{
    const bool changed = channel.quality != "ok" || !std::isfinite(channel.value) || std::fabs(channel.value - newValue) > 1e-6;
    channel.value = newValue;
    channel.quality = "ok";
    channel.lastSuccess = ts;
    channel.sampleId = sampleId;
    if (object && changed) {
        object->emitSignal("Changed").onInterface(kReadInterface).withArguments(channel.name);
    }
}

void Service::refreshAll(sdbus::IObject* object)
{
    const auto ts = common::nowUnixSeconds();
    // Coherent SCD40 sample group: if any raw/scale file is missing or unreadable, reject
    // all three channels together with NaN rather than mixing stale/new values or zeroing.
    if (!config_.iioDirectory.empty()) {
        const auto co2Raw = readDoubleFile(config_.iioDirectory / "in_concentration_co2_raw");
        const auto tempRaw = readDoubleFile(config_.iioDirectory / "in_temp_raw");
        const auto tempScale = readDoubleFile(config_.iioDirectory / "in_temp_scale");
        const auto humRaw = readDoubleFile(config_.iioDirectory / "in_humidityrelative_raw");
        const auto humScale = readDoubleFile(config_.iioDirectory / "in_humidityrelative_scale");

        if (co2Raw && tempRaw && tempScale && humRaw && humScale) {
            const auto sid = ++nextSampleId_;
            updateOk(channels_["co2"], *co2Raw, ts, sid, object);
            updateOk(channels_["temperature"], (*tempRaw * *tempScale) / 1000.0 - 45.0, ts, sid, object);
            updateOk(channels_["humidity"], (*humRaw * *humScale) / 1000.0, ts, sid, object);
        }
        else {
            markError(channels_["co2"], object);
            markError(channels_["temperature"], object);
            markError(channels_["humidity"], object);
        }
    }

    if (!config_.ambientFile.empty()) {
        if (const auto lux = readDoubleFile(config_.ambientFile)) {
            updateOk(channels_["ambient_lux"], *lux, ts, ++nextSampleId_, object);
        }
        else {
            markError(channels_["ambient_lux"], object);
        }
    }
}

} // namespace bee::sensors
