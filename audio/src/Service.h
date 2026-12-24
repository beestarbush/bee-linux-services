#pragma once

#include "Config.h"
#include "GstreamerPipeline.h"
#include "PreloadCache.h"

#include <sdbus-c++/sdbus-c++.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>

namespace bee::audio
{

class Service
{
  public:
    explicit Service(const Config& config);

    void registerInterfaces(sdbus::IObject& object);
    void run(sdbus::IConnection& connection, sdbus::IObject& object);

  private:
    using Options = std::map<std::string, sdbus::Variant>;

    struct PlayOptions
    {
        std::string mode = "queue";
        double gain = 1.0;
        std::uint32_t repeat = 1;
    };

    struct Playback
    {
        std::string state = "queued";
        bool queuedMode = false;
        double gain = 1.0;
        std::uint32_t remaining = 1;
        sdbus::UnixFd source;
        AudioBytes preloadedBytes;
        std::unique_ptr<GstreamerPipeline> pipeline;
    };

    PlayOptions parsePlayOptions(const Options& options) const;
    std::uint32_t allocatePlaybackSlot(sdbus::IObject& object, const std::string& mode);
    std::uint32_t play(sdbus::IObject& object, sdbus::UnixFd sourceFd, const Options& options);
    std::uint32_t playPreloaded(sdbus::IObject& object, std::uint32_t handle, const Options& options);
    std::uint32_t stop(sdbus::IObject& object, std::uint32_t id);
    void finish(sdbus::IObject& object, std::uint32_t id, Playback& playback, const char* reason);
    void startOrFail(sdbus::IObject& object, std::uint32_t id, Playback& playback);
    void processPlayback(sdbus::IObject& object);
    void appendRecord(const std::string& record) const;

    std::filesystem::path recordingFile_;
    std::string sink_;
    PreloadCache preloadCache_;
    std::map<std::uint32_t, Playback> playbacks_;
    std::uint32_t nextPlaybackId_ = 1;
    std::size_t activePlaybacks_ = 0;
    std::uint8_t volume_ = 100;
    std::uint64_t startedAt_;
};

} // namespace bee::audio
