#include <sdbus-c++/sdbus-c++.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unistd.h>
#include <vector>

namespace
{

constexpr auto serviceName = "org.bee.Audio";
constexpr auto objectPath = "/org/bee/Audio";
constexpr auto serviceInterface = "org.bee.Service";
constexpr auto playbackInterface = "org.bee.Audio.Playback";
constexpr auto controlInterface = "org.bee.Audio.Control";
int assertions = 0;

void check(bool condition, const std::string& description)
{
    ++assertions;
    if (!condition) {
        throw std::runtime_error("assertion failed: " + description);
    }
}

template <typename Callback>
void expectError(Callback callback, const std::string& expected, const std::string& description)
{
    try {
        callback();
    } catch (const sdbus::Error& error) {
        check(error.getName() == expected, description);
        return;
    }
    check(false, description + " should fail");
}

void testGstreamer(const char* valid, const char* mp3, const char* invalid)
{
    using namespace std::chrono_literals;
    std::mutex mutex;
    std::condition_variable ready;
    std::vector<std::pair<std::uint32_t, std::string>> completions;
    auto proxy = sdbus::createProxy(sdbus::createSessionBusConnection(),
                                    sdbus::ServiceName{serviceName},
                                    sdbus::ObjectPath{objectPath});
    proxy->registerSignalHandler(sdbus::InterfaceName{playbackInterface}, sdbus::SignalName{"Finished"}, [&](sdbus::Signal signal) {
        std::uint32_t id{};
        std::string reason;
        signal >> id >> reason;
        std::lock_guard lock(mutex);
        completions.emplace_back(id, std::move(reason));
        ready.notify_one();
    });
    const auto play = [&](const char* path, const char* mode, std::uint32_t repeat = 1) {
        const int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            throw std::runtime_error("could not open audio fixture");
        }
        sdbus::UnixFd source(fd, sdbus::adopt_fd);
        const std::map<std::string, sdbus::Variant> options{
            {"mode", sdbus::Variant(std::string(mode))},
            {"repeat", sdbus::Variant(repeat)}};
        std::uint32_t id{};
        proxy->callMethod("Play").onInterface(playbackInterface).withArguments(source, options).storeResultsTo(id);
        return id;
    };
    const auto expect = [&](std::uint32_t id, const char* reason) {
        std::unique_lock lock(mutex);
        check(ready.wait_for(lock, 4s, [&] {
            return !completions.empty();
        }),
              "completion arrived");
        check(completions.front() == std::pair{id, std::string(reason)},
              "expected completion for id " + std::to_string(id) + ": " + reason);
        completions.erase(completions.begin());
    };
    const auto sequenceStarted = std::chrono::steady_clock::now();
    const auto first = play(valid, "queue", 2);
    const auto second = play(valid, "queue");
    std::string state;
    proxy->callMethod("GetPlayback").onInterface(playbackInterface).withArguments(second).storeResultsTo(state);
    check(state == "queued", "second request waits for the first sequence");
    expect(first, "ended");
    check(std::chrono::steady_clock::now() - sequenceStarted >= 900ms, "two half-second passes precede completion");
    expect(second, "ended");

    const auto old = play(valid, "queue", 4);
    const auto superseded = play(valid, "queue");
    const auto replacement = play(valid, "replace");
    expect(old, "stopped");
    expect(superseded, "stopped");
    expect(replacement, "ended");

    const auto bad = play(invalid, "concurrent");
    expect(bad, "error");
    const auto longSequence = play(valid, "queue", 4);
    const auto concurrent = play(mp3, "concurrent");
    expect(concurrent, "ended");
    std::uint32_t stopped{};
    proxy->callMethod("Stop").onInterface(playbackInterface).withArguments(longSequence).storeResultsTo(stopped);
    check(stopped == 1, "the queued sequence was still running when concurrent MP3 ended");
    expect(longSequence, "stopped");

    // Preload WAV once, play two concurrent instances from the same handle, then unload.
    std::uint32_t handle{};
    {
        const int fd = open(valid, O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            throw std::runtime_error("could not open audio fixture for preload");
        }
        sdbus::UnixFd source(fd, sdbus::adopt_fd);
        proxy->callMethod("Preload").onInterface(playbackInterface).withArguments(source).storeResultsTo(handle);
    }
    check(handle != 0, "Preload returns a nonzero handle");
    const std::map<std::string, sdbus::Variant> concurrentOpts{
        {"mode", sdbus::Variant(std::string("concurrent"))}};
    std::uint32_t preloadedA{};
    std::uint32_t preloadedB{};
    proxy->callMethod("PlayPreloaded").onInterface(playbackInterface).withArguments(handle, concurrentOpts).storeResultsTo(preloadedA);
    proxy->callMethod("PlayPreloaded").onInterface(playbackInterface).withArguments(handle, concurrentOpts).storeResultsTo(preloadedB);
    std::set<std::uint32_t> expectedPreloaded{preloadedA, preloadedB};
    for (int i = 0; i < 2; ++i) {
        std::unique_lock lock(mutex);
        check(ready.wait_for(lock, 4s, [&] {
            return !completions.empty();
        }),
              "preloaded completion arrived");
        const auto [doneId, reason] = completions.front();
        completions.erase(completions.begin());
        check(reason == "ended" && expectedPreloaded.erase(doneId) == 1,
              "concurrent preloaded playback ended cleanly");
    }
    proxy->callMethod("Unload").onInterface(playbackInterface).withArguments(handle);
    expectError([&] {
        std::uint32_t id{};
        proxy->callMethod("PlayPreloaded").onInterface(playbackInterface).withArguments(handle, concurrentOpts).storeResultsTo(id);
    },
                "org.bee.Error.NotFound",
                "unloaded preload handle is rejected");
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc == 5 && std::string(argv[1]) == "--gstreamer") {
            testGstreamer(argv[2], argv[3], argv[4]);
            std::cout << assertions << " GStreamer playback assertions passed\n";
            return 0;
        }
        if (argc != 3) {
            throw std::runtime_error("expected recording sink and source file paths");
        }
        const std::string sourcePath = argv[2];
        std::mutex signalMutex;
        std::condition_variable signalCondition;
        bool receivedFinished = false;
        std::uint32_t finishedId = 0;
        std::string finishedReason;
        auto proxy = sdbus::createProxy(sdbus::createSessionBusConnection(),
                                        sdbus::ServiceName{serviceName},
                                        sdbus::ObjectPath{objectPath});

        std::tuple<std::string, std::string> info;
        proxy->callMethod("Info").onInterface(serviceInterface).storeResultsTo(info);
        check(std::get<0>(info) == "audio" && std::get<1>(info).starts_with("0.0.0-"), "Info is stable and parseable");

        std::tuple<std::string, std::string, std::uint64_t> health;
        proxy->callMethod("Health").onInterface(serviceInterface).storeResultsTo(health);
        check(std::get<0>(health) == "ok" && std::get<2>(health) > 0, "Health reports ready since startup");

        std::vector<sdbus::Struct<std::string, std::string, std::string>> selfTest;
        proxy->callMethod("SelfTest").onInterface(serviceInterface).storeResultsTo(selfTest);
        check(selfTest.size() == 1, "SelfTest returns one bounded sink check");

        std::uint8_t volume = 0;
        proxy->callMethod("SetVolume").onInterface(controlInterface).withArguments(std::uint8_t{42}).storeResultsTo(volume);
        check(volume == 42, "SetVolume acknowledges applied value");
        volume = 0;
        proxy->callMethod("GetVolume").onInterface(controlInterface).storeResultsTo(volume);
        check(volume == 42, "GetVolume returns current value");
        expectError([&] {
            proxy->callMethod("SetVolume").onInterface(controlInterface).withArguments(std::uint8_t{101}).storeResultsTo(volume);
        },
                    "org.bee.Error.InvalidArgument",
                    "volume above 100 is rejected");
        proxy->callMethod("GetVolume").onInterface(controlInterface).storeResultsTo(volume);
        check(volume == 42, "rejected volume does not change current value");

        using Options = std::map<std::string, sdbus::Variant>;
        const auto openSource = [&sourcePath](int flags = O_RDONLY | O_CLOEXEC) {
            const int fd = open(sourcePath.c_str(), flags);
            if (fd < 0) {
                throw std::runtime_error("could not open audio fixture");
            }
            return sdbus::UnixFd(fd, sdbus::adopt_fd);
        };
        const auto play = [&proxy, &openSource](const Options& playOptions) {
            auto sourceFd = openSource();
            std::uint32_t id = 0;
            proxy->callMethod("Play").onInterface(playbackInterface).withArguments(sourceFd, playOptions).storeResultsTo(id);
            return id;
        };
        const Options options{
            {"mode", sdbus::Variant(std::string("queue"))},
            {"gain", sdbus::Variant(0.5)},
            {"repeat", sdbus::Variant(std::uint32_t{3})},
        };
        std::uint32_t playbackId = play(options);
        check(playbackId != 0, "Play returns a nonzero id");

        std::string playbackState;
        proxy->callMethod("GetPlayback").onInterface(playbackInterface).withArguments(playbackId).storeResultsTo(playbackState);
        check(playbackState == "playing", "accepted playback has a queryable state");

        proxy->registerSignalHandler(sdbus::InterfaceName{playbackInterface},
                                     sdbus::SignalName{"Finished"},
                                     [&](sdbus::Signal signal) {
                                         std::uint32_t id = 0;
                                         std::string reason;
                                         signal >> id >> reason;
                                         std::lock_guard lock(signalMutex);
                                         finishedId = id;
                                         finishedReason = std::move(reason);
                                         receivedFinished = true;
                                         signalCondition.notify_one();
                                     });

        std::uint32_t stopped = 0;
        proxy->callMethod("Stop").onInterface(playbackInterface).withArguments(playbackId).storeResultsTo(stopped);
        check(stopped == 1, "Stop ends the requested playback");
        {
            std::unique_lock lock(signalMutex);
            check(signalCondition.wait_for(lock, std::chrono::seconds(1), [&] {
                return receivedFinished;
            }),
                  "Finished signal arrives after Stop");
            check(finishedId == playbackId && finishedReason == "stopped",
                  "Finished signal identifies the stopped playback");
        }
        proxy->callMethod("GetPlayback").onInterface(playbackInterface).withArguments(playbackId).storeResultsTo(playbackState);
        check(playbackState == "finished", "stopped playback remains queryable");

        expectError([&] {
            auto writeOnly = openSource(O_WRONLY | O_CLOEXEC);
            proxy->callMethod("Play").onInterface(playbackInterface).withArguments(writeOnly, Options{}).storeResultsTo(playbackId);
        },
                    "org.bee.Error.InvalidArgument",
                    "write-only source fd is rejected");

        expectError([&] {
            auto pathOnly = openSource(O_PATH | O_CLOEXEC);
            proxy->callMethod("Play").onInterface(playbackInterface).withArguments(pathOnly, Options{}).storeResultsTo(playbackId);
        },
                    "org.bee.Error.InvalidArgument",
                    "path-only source fd is rejected");

        expectError([&] {
            const auto directoryPath = std::filesystem::path(sourcePath).parent_path();
            const int fd = open(directoryPath.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (fd < 0) {
                throw std::runtime_error("could not open audio fixture directory");
            }
            sdbus::UnixFd directory(fd, sdbus::adopt_fd);
            proxy->callMethod("Play").onInterface(playbackInterface).withArguments(directory, Options{}).storeResultsTo(playbackId);
        },
                    "org.bee.Error.InvalidArgument",
                    "non-regular source fd is rejected");

        expectError([&] {
            play(Options{
                {"unknown", sdbus::Variant(std::string("value"))}});
        },
                    "org.bee.Error.InvalidArgument",
                    "unknown options are rejected");

        expectError([&] {
            play(Options{
                {"gain", sdbus::Variant(1.5)}});
        },
                    "org.bee.Error.InvalidArgument",
                    "out-of-range gain is rejected");

        expectError([&] {
            play(Options{
                {"repeat", sdbus::Variant(std::uint32_t{65})}});
        },
                    "org.bee.Error.InvalidArgument",
                    "excessive repetition is rejected");

        std::vector<std::uint32_t> activeIds;
        for (std::uint32_t count = 0; count < 16; ++count) {
            activeIds.push_back(play(Options{}));
        }
        expectError([&] {
            playbackId = play(Options{});
        },
                    "org.bee.Error.Busy",
                    "playback capacity is bounded");
        proxy->callMethod("Stop").onInterface(playbackInterface).withArguments(std::uint32_t{0}).storeResultsTo(stopped);
        check(stopped == activeIds.size(), "Stop with id zero stops all active playback");

        std::uint32_t preloadHandle = 0;
        {
            auto sourceFd = openSource();
            proxy->callMethod("Preload").onInterface(playbackInterface).withArguments(sourceFd).storeResultsTo(preloadHandle);
        }
        check(preloadHandle != 0, "Preload returns a nonzero handle in recording mode");
        std::uint32_t preloadedPlayId = 0;
        proxy->callMethod("PlayPreloaded").onInterface(playbackInterface).withArguments(preloadHandle, Options{{"mode", sdbus::Variant(std::string("concurrent"))}}).storeResultsTo(preloadedPlayId);
        check(preloadedPlayId != 0, "PlayPreloaded returns a nonzero playback id");
        proxy->callMethod("Stop").onInterface(playbackInterface).withArguments(preloadedPlayId).storeResultsTo(stopped);
        check(stopped == 1, "Stop ends preloaded playback");
        proxy->callMethod("Unload").onInterface(playbackInterface).withArguments(preloadHandle);
        expectError([&] {
            proxy->callMethod("Unload").onInterface(playbackInterface).withArguments(preloadHandle);
        },
                    "org.bee.Error.NotFound",
                    "unloading an unknown handle returns NotFound");

        std::ifstream records(argv[1]);
        const std::string contents((std::istreambuf_iterator<char>(records)),
                                   std::istreambuf_iterator<char>());
        check(contents.find("PLAY\t" + std::to_string(playbackId) + "\tfd:") != std::string::npos,
              "playback request reaches the recording sink");
        check(contents.find("PRELOAD\t" + std::to_string(preloadHandle) + "\tfd:") != std::string::npos,
              "preload reaches the recording sink");
        check(contents.find("PLAY_PRELOADED\t" + std::to_string(preloadedPlayId) + "\t" +
                            std::to_string(preloadHandle)) != std::string::npos,
              "preloaded playback reaches the recording sink");
        check(contents.find("STOP\t" + std::to_string(playbackId)) != std::string::npos,
              "stop request reaches the recording sink");
        std::cout << assertions << " audio service assertions passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
