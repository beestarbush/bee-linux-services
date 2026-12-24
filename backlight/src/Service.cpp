#include "Service.h"
#include "DbusErrors.h"
#include "DbusHelper.h"
#include "Log.h"
#include "Time.h"
#include "Version.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace bee::backlight
{
namespace
{
constexpr auto kControlInterface = "org.bee.Backlight.Control";
constexpr auto kStatusInterface = "org.bee.Backlight.Status";

std::uint64_t percentToRaw(std::uint8_t percent, std::uint64_t maxRaw)
{
    const double scaled = (static_cast<double>(percent) / 100.0) * static_cast<double>(maxRaw);
    return static_cast<std::uint64_t>(std::llround(scaled));
}

std::uint8_t rawToPercent(std::uint64_t raw, std::uint64_t maxRaw)
{
    const std::uint64_t clamped = std::min(raw, maxRaw);
    const double scaled = (static_cast<double>(clamped) * 100.0) / static_cast<double>(maxRaw);
    const auto rounded = static_cast<std::uint64_t>(std::llround(scaled));
    return static_cast<std::uint8_t>(std::min<std::uint64_t>(rounded, 100));
}
} // namespace

std::uint64_t Service::readUnsignedFile(const std::filesystem::path& path)
{
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("cannot read " + path.string());
    }

    std::uint64_t value = 0;
    input >> value;
    if (!input) {
        throw std::runtime_error("invalid integer in " + path.string());
    }

    return value;
}

Service::Service(std::filesystem::path sysfsDirectory)
    : sysfsDirectory_(std::move(sysfsDirectory)),
      startedAt_(common::nowUnixSeconds())
{
    if (!std::filesystem::is_directory(sysfsDirectory_)) {
        throw std::runtime_error("backlight sysfs dir does not exist: " + sysfsDirectory_.string());
    }

    maxBrightness_ = readUnsignedFile(sysfsDirectory_ / "max_brightness");
    if (maxBrightness_ == 0) {
        throw std::runtime_error("max_brightness must be > 0");
    }

    (void)readUnsignedFile(sysfsDirectory_ / "brightness");
    common::logInfo("backlight", "initialized sysfs max_brightness=" + std::to_string(maxBrightness_));
}

void Service::registerInterfaces(sdbus::IObject& object)
{
    common::registerCommonInterface(
        object,
        "backlight",
        common::kVersion,
        [this] {
            return common::HealthResult{"ok", "", startedAt_};
        },
        [this] {
            const bool readable = std::filesystem::is_regular_file(sysfsDirectory_ / "brightness") &&
                                  std::filesystem::is_regular_file(sysfsDirectory_ / "max_brightness");
            return std::vector<common::SelfTestEntry>{
                common::SelfTestEntry{"sysfs-backlight", readable ? "ok" : "failed", "max=" + std::to_string(maxBrightness_)},
            };
        });

    object.addVTable(
              sdbus::registerMethod("SetBrightness")
                  .withInputParamNames("percent")
                  .withOutputParamNames("applied")
                  .implementedAs([this, &object](std::uint8_t percent) {
                      return setBrightness(object, percent);
                  }))
        .forInterface(kControlInterface);

    object.addVTable(
              sdbus::registerMethod("GetBrightness")
                  .withOutputParamNames("percent")
                  .implementedAs([this] {
                      return getBrightness();
                  }),
              sdbus::registerSignal("BrightnessChanged").withParameters<std::uint8_t>("percent"))
        .forInterface(kStatusInterface);
}

std::uint8_t Service::setBrightness(sdbus::IObject& object, std::uint8_t percent)
{
    if (percent > 100) {
        common::failInvalidArgument("brightness must be between 0 and 100");
    }

    const std::uint64_t raw = percentToRaw(percent, maxBrightness_);

    std::ofstream output(sysfsDirectory_ / "brightness", std::ios::trunc);
    if (!output) {
        common::failUnavailable("cannot open brightness sysfs file for writing");
    }

    output << raw << '\n';
    output.flush();
    if (!output) {
        common::failUnavailable("failed writing brightness sysfs file");
    }

    object.emitSignal("BrightnessChanged").onInterface(kStatusInterface).withArguments(percent);
    return percent;
}

std::uint8_t Service::getBrightness() const
{
    try {
        const std::uint64_t raw = readUnsignedFile(sysfsDirectory_ / "brightness");
        return rawToPercent(raw, maxBrightness_);
    } catch (const std::exception& error) {
        common::failUnavailable(error.what());
    }
}

} // namespace bee::backlight
