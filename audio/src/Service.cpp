#include "Service.h"
#include "DbusErrors.h"
#include "DbusHelper.h"
#include "Time.h"
#include "Version.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace bee::audio
{
namespace
{
constexpr auto kPlaybackInterface = "org.bee.Audio.Playback";
constexpr auto kControlInterface = "org.bee.Audio.Control";
constexpr std::uint32_t kStopAllPlaybacks = 0;
constexpr std::size_t kMaxActivePlaybacks = 16;
constexpr std::size_t kMaxPlaybackHistory = 128;
constexpr std::uint32_t kMaxRepeatCount = 64;
} // namespace

Service::Service(const Config& config)
    : recordingFile_(config.recordingFile),
      sink_(config.sink),
      startedAt_(common::nowUnixSeconds())
{
    if (!recordingFile_.empty()) {
        std::ofstream output(recordingFile_, std::ios::app);
        if (!output) {
            throw std::runtime_error("cannot open recording sink");
        }
    }
    else {
        GstreamerPipeline::initializeAndVerifyElements(sink_);
    }
}

void Service::registerInterfaces(sdbus::IObject& object)
{
    common::registerCommonInterface(
        object,
        "audio",
        common::kVersion,
        [this] {
            return common::HealthResult{"ok", "", startedAt_};
        },
        [this] {
            return std::vector<common::SelfTestEntry>{
                common::SelfTestEntry{recordingFile_.empty() ? "gstreamer-elements" : "recording-sink",
                                      "ok",
                                      "configured"},
            };
        });

    object
        .addVTable(
            sdbus::registerMethod("Play")
                .withInputParamNames("source_fd", "options")
                .withOutputParamNames("id")
                .implementedAs([this, &object](sdbus::UnixFd sourceFd, Options options) {
                    return play(object, std::move(sourceFd), options);
                }),
            sdbus::registerMethod("Preload")
                .withInputParamNames("source_fd")
                .withOutputParamNames("handle")
                .implementedAs([this](sdbus::UnixFd sourceFd) {
                    std::string label;
                    const std::uint32_t handle = preloadCache_.preload(sourceFd, label);
                    if (!recordingFile_.empty()) {
                        appendRecord("PRELOAD\t" + std::to_string(handle) + "\t" + label);
                    }
                    return handle;
                }),
            sdbus::registerMethod("PlayPreloaded")
                .withInputParamNames("handle", "options")
                .withOutputParamNames("id")
                .implementedAs([this, &object](std::uint32_t handle, Options options) {
                    return playPreloaded(object, handle, options);
                }),
            sdbus::registerMethod("Unload")
                .withInputParamNames("handle")
                .implementedAs([this](std::uint32_t handle) {
                    preloadCache_.unload(handle);
                    if (!recordingFile_.empty()) {
                        appendRecord("UNLOAD\t" + std::to_string(handle));
                    }
                }),
            sdbus::registerMethod("Stop")
                .withInputParamNames("id")
                .withOutputParamNames("stopped")
                .implementedAs([this, &object](std::uint32_t id) {
                    return stop(object, id);
                }),
            sdbus::registerMethod("GetPlayback")
                .withInputParamNames("id")
                .withOutputParamNames("state")
                .implementedAs([this](std::uint32_t id) {
                    const auto it = playbacks_.find(id);
                    if (it == playbacks_.end()) {
                        common::failNotFound("playback id not found");
                    }
                    return it->second.state;
                }),
            sdbus::registerSignal("Finished").withParameters<std::uint32_t, std::string>("id", "reason"))
        .forInterface(kPlaybackInterface);

    object
        .addVTable(sdbus::registerMethod("SetVolume")
                       .withInputParamNames("percent")
                       .withOutputParamNames("applied")
                       .implementedAs([this](std::uint8_t percent) {
                           if (percent > 100) {
                               common::failInvalidArgument("volume must be between 0 and 100");
                           }
                           volume_ = percent;
                           for (const auto& [id, playback] : playbacks_) {
                               if (playback.pipeline) {
                                   playback.pipeline->setLinearVolume(playback.gain * volume_ / 100.0);
                               }
                           }
                           return volume_;
                       }),
                   sdbus::registerMethod("GetVolume")
                       .withOutputParamNames("percent")
                       .implementedAs([this] {
                           return volume_;
                       }))
        .forInterface(kControlInterface);
}

void Service::run(sdbus::IConnection& connection, sdbus::IObject& object)
{
    if (!recordingFile_.empty()) {
        connection.enterEventLoop();
        return;
    }

    // Single-threaded poll() loop multiplexing sd-bus I/O with each active GStreamer bus FD.
    for (;;) {
        processPlayback(object);
        if (connection.processPendingEvent()) {
            continue;
        }

        const auto bus = connection.getEventLoopPollData();
        std::vector<pollfd> descriptors{{bus.fd, bus.events, 0}, {bus.eventFd, POLLIN, 0}};
        for (const auto& [id, playback] : playbacks_) {
            if (playback.pipeline && playback.pipeline->isActive()) {
                descriptors.push_back({playback.pipeline->pollFileDescriptor(), POLLIN, 0});
            }
        }

        if (poll(descriptors.data(), descriptors.size(), bus.getPollTimeout()) < 0 && errno != EINTR) {
            throw std::system_error(errno, std::generic_category(), "poll");
        }
    }
}

Service::PlayOptions Service::parsePlayOptions(const Options& options) const
{
    PlayOptions parsed;
    for (const auto& [key, value] : options) {
        if (key == "mode") {
            if (!value.containsValueOfType<std::string>()) {
                common::failInvalidArgument("mode must be a string");
            }
            parsed.mode = value.get<std::string>();
            if (parsed.mode != "replace" && parsed.mode != "queue" && parsed.mode != "concurrent") {
                common::failInvalidArgument("unsupported playback mode");
            }
        }
        else if (key == "gain") {
            if (!value.containsValueOfType<double>()) {
                common::failInvalidArgument("gain must be a double");
            }
            parsed.gain = value.get<double>();
            if (!std::isfinite(parsed.gain) || parsed.gain < 0.0 || parsed.gain > 1.0) {
                common::failInvalidArgument("gain must be between 0 and 1");
            }
        }
        else if (key == "repeat") {
            if (!value.containsValueOfType<std::uint32_t>()) {
                common::failInvalidArgument("repeat must be an unsigned integer");
            }
            parsed.repeat = value.get<std::uint32_t>();
            if (parsed.repeat == 0 || parsed.repeat > kMaxRepeatCount) {
                common::failInvalidArgument("repeat is outside the supported range");
            }
        }
        else {
            common::failInvalidArgument("unknown playback option: " + key);
        }
    }
    return parsed;
}

std::uint32_t Service::allocatePlaybackSlot(sdbus::IObject& object, const std::string& mode)
{
    if (recordingFile_.empty() && mode == "replace") {
        stop(object, kStopAllPlaybacks);
    }
    if (activePlaybacks_ >= kMaxActivePlaybacks) {
        common::failBusy("playback capacity reached");
    }

    while (playbacks_.size() >= kMaxPlaybackHistory) {
        const auto finished = std::find_if(playbacks_.begin(), playbacks_.end(), [](const auto& entry) {
            return entry.second.state == "finished";
        });
        if (finished == playbacks_.end()) {
            common::failBusy("playback history capacity reached");
        }
        playbacks_.erase(finished);
    }

    return nextPlaybackId_++;
}

std::uint32_t Service::play(sdbus::IObject& object, sdbus::UnixFd sourceFd, const Options& options)
{
    const std::string sourceLabel = PreloadCache::validateSource(sourceFd);
    const auto parsed = parsePlayOptions(options);
    const std::uint32_t id = allocatePlaybackSlot(object, parsed.mode);
    const bool rendersAudio = recordingFile_.empty();

    if (!rendersAudio) {
        appendRecord("PLAY\t" + std::to_string(id) + "\t" + sourceLabel + "\t" + parsed.mode + "\t" +
                     std::to_string(parsed.gain) + "\t" + std::to_string(parsed.repeat));
    }

    auto& playback = playbacks_[id];
    if (rendersAudio) {
        playback.source = std::move(sourceFd);
        playback.queuedMode = parsed.mode != "concurrent";
        playback.gain = parsed.gain;
        playback.remaining = parsed.repeat;
    }
    else {
        playback.state = "playing";
    }

    ++activePlaybacks_;
    return id;
}

std::uint32_t Service::playPreloaded(sdbus::IObject& object,
                                     std::uint32_t handle,
                                     const Options& options)
{
    AudioBytes bytes = preloadCache_.find(handle);
    const auto parsed = parsePlayOptions(options);
    const std::uint32_t id = allocatePlaybackSlot(object, parsed.mode);
    const bool rendersAudio = recordingFile_.empty();

    if (!rendersAudio) {
        appendRecord("PLAY_PRELOADED\t" + std::to_string(id) + "\t" + std::to_string(handle) + "\t" +
                     parsed.mode + "\t" + std::to_string(parsed.gain) + "\t" +
                     std::to_string(parsed.repeat));
    }

    auto& playback = playbacks_[id];
    if (rendersAudio) {
        playback.preloadedBytes = std::move(bytes);
        playback.queuedMode = parsed.mode != "concurrent";
        playback.gain = parsed.gain;
        playback.remaining = parsed.repeat;
    }
    else {
        playback.state = "playing";
    }

    ++activePlaybacks_;
    return id;
}

std::uint32_t Service::stop(sdbus::IObject& object, std::uint32_t id)
{
    std::uint32_t stopped = 0;
    for (auto& [playbackId, playback] : playbacks_) {
        if (playback.state != "finished" && (id == kStopAllPlaybacks || playbackId == id)) {
            if (!recordingFile_.empty()) {
                appendRecord("STOP\t" + std::to_string(playbackId));
            }
            finish(object, playbackId, playback, "stopped");
            ++stopped;
        }
    }
    return stopped;
}

void Service::finish(sdbus::IObject& object,
                     std::uint32_t id,
                     Playback& playback,
                     const char* reason)
{
    playback.pipeline.reset();
    playback.source = sdbus::UnixFd{};
    playback.preloadedBytes.reset();
    playback.state = "finished";
    --activePlaybacks_;
    object.emitSignal("Finished").onInterface(kPlaybackInterface).withArguments(id, std::string(reason));
}

void Service::startOrFail(sdbus::IObject& object, std::uint32_t id, Playback& playback)
{
    try {
        const double linearVolume = playback.gain * volume_ / 100.0;
        if (playback.preloadedBytes) {
            playback.pipeline = std::make_unique<GstreamerPipeline>(sink_, playback.preloadedBytes, linearVolume);
        }
        else {
            playback.pipeline = std::make_unique<GstreamerPipeline>(sink_, playback.source.get(), linearVolume);
        }
        playback.state = "playing";
    } catch (const std::runtime_error& error) {
        std::cerr << "bee-audio: playback " << id << ": " << error.what() << '\n';
        finish(object, id, playback, "error");
    }
}

void Service::processPlayback(sdbus::IObject& object)
{
    for (auto& [id, playback] : playbacks_) {
        if (!playback.pipeline) {
            continue;
        }

        std::string errorDetail;
        const PipelineOutcome outcome = playback.pipeline->pollOutcome(errorDetail);
        if (outcome == PipelineOutcome::Running) {
            continue;
        }

        if (outcome == PipelineOutcome::Error) {
            std::cerr << "bee-audio: playback " << id << ": " << errorDetail << '\n';
            finish(object, id, playback, "error");
        }
        else if (--playback.remaining == 0) {
            finish(object, id, playback, "ended");
        }
        else {
            playback.pipeline.reset();
            startOrFail(object, id, playback);
        }
    }

    bool queueActive = std::any_of(playbacks_.begin(), playbacks_.end(), [](const auto& entry) {
        return entry.second.queuedMode && entry.second.state == "playing";
    });
    for (auto& [id, playback] : playbacks_) {
        if (playback.state == "queued" && (!playback.queuedMode || !queueActive)) {
            startOrFail(object, id, playback);
            queueActive |= playback.queuedMode && playback.state == "playing";
        }
    }
}

void Service::appendRecord(const std::string& record) const
{
    std::ofstream output(recordingFile_, std::ios::app);
    if (!output) {
        common::failInternal("cannot open recording sink");
    }
    output << record << '\n';
    output.flush();
    if (!output) {
        common::failInternal("cannot write recording sink");
    }
}

} // namespace bee::audio
