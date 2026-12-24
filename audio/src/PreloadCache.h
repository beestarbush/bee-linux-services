#pragma once

#include <sdbus-c++/sdbus-c++.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bee::audio
{

using AudioBytes = std::shared_ptr<const std::vector<std::uint8_t>>;

struct PreloadedAsset
{
    std::string label;
    AudioBytes bytes;
};

// Bounded in-memory cache for preloaded audio assets (e.g. 1 Hz tick/tock).
class PreloadCache
{
  public:
    static std::string validateSource(const sdbus::UnixFd& sourceFd);

    std::uint32_t preload(const sdbus::UnixFd& sourceFd, std::string& labelOut);
    AudioBytes find(std::uint32_t handle) const;
    void unload(std::uint32_t handle);

  private:
    std::map<std::uint32_t, PreloadedAsset> entries_;
    std::size_t totalBytes_ = 0;
    std::uint32_t nextHandle_ = 1;
};

} // namespace bee::audio
