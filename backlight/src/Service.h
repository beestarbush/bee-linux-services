#pragma once

#include <sdbus-c++/sdbus-c++.h>

#include <cstdint>
#include <filesystem>

namespace bee::backlight
{

class Service
{
  public:
    explicit Service(std::filesystem::path sysfsDirectory);

    void registerInterfaces(sdbus::IObject& object);

  private:
    static std::uint64_t readUnsignedFile(const std::filesystem::path& path);
    std::uint8_t setBrightness(sdbus::IObject& object, std::uint8_t percent);
    std::uint8_t getBrightness() const;

    std::filesystem::path sysfsDirectory_;
    std::uint64_t maxBrightness_ = 0;
    std::uint64_t startedAt_;
};

} // namespace bee::backlight
