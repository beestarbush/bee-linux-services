#include <sdbus-c++/sdbus-c++.h>

#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unistd.h>
#include <vector>

namespace
{

constexpr auto serviceName = "org.bee.Store";
constexpr auto objectPath = "/org/bee/Store";
constexpr auto serviceInterface = "org.bee.Service";
constexpr auto filesInterface = "org.bee.Store.Files";
constexpr auto dataInterface = "org.bee.Store.Data";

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
        check(error.getName() == expected,
              description + " (got " + std::string(error.getName()) + ")");
        return;
    }
    check(false, description + " should fail");
}

std::string readAllFd(int fd)
{
    std::string out;
    char buf[1024];
    off_t off = 0;
    for (;;) {
        const ssize_t n = pread(fd, buf, sizeof(buf), off);
        if (n <= 0) {
            break;
        }
        out.append(buf, static_cast<std::size_t>(n));
        off += n;
    }
    return out;
}

sdbus::UnixFd openReadOnly(const std::filesystem::path& path)
{
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        throw std::runtime_error("cannot open fixture: " + path.string());
    }
    return sdbus::UnixFd(fd, sdbus::adopt_fd);
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc == 5 && std::string(argv[1]) == "--upload") {
            auto proxy = sdbus::createProxy(sdbus::createSessionBusConnection(),
                                            sdbus::ServiceName{serviceName},
                                            sdbus::ObjectPath{objectPath});
            std::tuple<std::string, std::uint64_t> putRes;
            proxy->callMethod("Put").onInterface(filesInterface).withArguments(std::string(argv[2]), std::string(argv[3]), openReadOnly(argv[4]), true).storeResultsTo(putRes);
            return 0;
        }
        if (argc != 3) {
            throw std::runtime_error("expected fixture dir and store data dir");
        }
        const std::filesystem::path fixtureDir = argv[1];
        const std::filesystem::path dataDir = argv[2];

        auto proxy = sdbus::createProxy(sdbus::createSessionBusConnection(),
                                        sdbus::ServiceName{serviceName},
                                        sdbus::ObjectPath{objectPath});

        // Common org.bee.Service checks
        std::tuple<std::string, std::string> info;
        proxy->callMethod("Info").onInterface(serviceInterface).storeResultsTo(info);
        check(std::get<0>(info) == "store" && std::get<1>(info).starts_with("0.0.0-"),
              "Info matches store version format");

        std::tuple<std::string, std::string, std::uint64_t> health;
        proxy->callMethod("Health").onInterface(serviceInterface).storeResultsTo(health);
        check(std::get<0>(health) == "ok" && std::get<2>(health) > 0, "Health is ok");

        // Abandoned temp file must have been cleaned up on startup.
        check(!std::filesystem::exists(dataDir / "files" / "media" / ".tmp-abandoned"),
              "abandoned temporary files are cleaned up on startup");

        // Files.Put / Open / List / Delete
        const auto smallFile = fixtureDir / "hello.wav";
        const auto updatedFile = fixtureDir / "updated.wav";
        const auto oversizedFile = fixtureDir / "oversized.wav";

        std::tuple<std::string, std::uint64_t> putRes;
        proxy->callMethod("Put").onInterface(filesInterface).withArguments(std::string("media"), std::string("tick.wav"), openReadOnly(smallFile), false).storeResultsTo(putRes);
        check(std::get<0>(putRes) == "tick.wav" && std::get<1>(putRes) == 11, "Files.Put stores file atomically");

        expectError([&] {
            proxy->callMethod("Put").onInterface(filesInterface).withArguments(std::string("media"), std::string("tick.wav"), openReadOnly(updatedFile), false).storeResultsTo(putRes);
        },
                    "org.bee.Error.Conflict",
                    "Files.Put without overwrite rejects existing file");

        proxy->callMethod("Put").onInterface(filesInterface).withArguments(std::string("media"), std::string("tick.wav"), openReadOnly(updatedFile), true).storeResultsTo(putRes);
        check(std::get<1>(putRes) == 14, "Files.Put with overwrite replaces existing file");

        sdbus::UnixFd openedFd;
        proxy->callMethod("Open").onInterface(filesInterface).withArguments(std::string("media"), std::string("tick.wav")).storeResultsTo(openedFd);
        check(readAllFd(openedFd.get()) == "updated-audio\n", "Files.Open returns updated bytes");

        expectError([&] {
            proxy->callMethod("Put").onInterface(filesInterface).withArguments(std::string("media"), std::string("../escape.wav"), openReadOnly(smallFile), true).storeResultsTo(putRes);
        },
                    "org.bee.Error.InvalidArgument",
                    "path traversal filename is rejected");

        expectError([&] {
            proxy->callMethod("Put").onInterface(filesInterface).withArguments(std::string("media"), std::string("script.sh"), openReadOnly(smallFile), true).storeResultsTo(putRes);
        },
                    "org.bee.Error.InvalidArgument",
                    "disallowed extension is rejected");

        expectError([&] {
            proxy->callMethod("Put").onInterface(filesInterface).withArguments(std::string("media"), std::string("big.wav"), openReadOnly(oversizedFile), true).storeResultsTo(putRes);
        },
                    "org.bee.Error.InvalidArgument",
                    "oversized file is rejected");

        std::vector<sdbus::Struct<std::string, std::uint64_t, std::uint64_t, std::string>> files;
        proxy->callMethod("List").onInterface(filesInterface).withArguments(std::string("media"), std::string("tick")).storeResultsTo(files);
        check(files.size() == 1 && std::get<0>(files[0]) == "tick.wav" && std::get<3>(files[0]) == "wav",
              "Files.List returns matching metadata");

        proxy->callMethod("Delete").onInterface(filesInterface).withArguments(std::string("media"), std::string("tick.wav"));
        expectError([&] {
            proxy->callMethod("Open").onInterface(filesInterface).withArguments(std::string("media"), std::string("tick.wav")).storeResultsTo(openedFd);
        },
                    "org.bee.Error.NotFound",
                    "deleted file is no longer openable");

        // Data.Put / Get / List / Delete with revisions and Conflict
        std::uint64_t rev = 0;
        proxy->callMethod("Put").onInterface(dataInterface).withArguments(std::string("settings"), std::string("system"), std::string("{\"volume\":70}"), std::int64_t{0}).storeResultsTo(rev);
        check(rev == 1, "initial Data.Put starts at rev 1");

        expectError([&] {
            proxy->callMethod("Put").onInterface(dataInterface).withArguments(std::string("settings"), std::string("system"), std::string("{\"volume\":50}"), std::int64_t{0}).storeResultsTo(rev);
        },
                    "org.bee.Error.Conflict",
                    "create-only if_rev=0 conflicts on existing key");

        proxy->callMethod("Put").onInterface(dataInterface).withArguments(std::string("settings"), std::string("system"), std::string("{\"volume\":55}"), std::int64_t{1}).storeResultsTo(rev);
        check(rev == 2, "conditional Data.Put increments rev to 2");

        expectError([&] {
            proxy->callMethod("Put").onInterface(dataInterface).withArguments(std::string("settings"), std::string("system"), std::string("{\"volume\":10}"), std::int64_t{1}).storeResultsTo(rev);
        },
                    "org.bee.Error.Conflict",
                    "stale if_rev conflicts");

        std::tuple<std::uint64_t, std::string> record;
        proxy->callMethod("Get").onInterface(dataInterface).withArguments(std::string("settings"), std::string("system")).storeResultsTo(record);
        check(std::get<0>(record) == 2 && std::get<1>(record) == "{\"volume\":55}",
              "Data.Get returns committed revision and value");

        proxy->callMethod("Put").onInterface(dataInterface).withArguments(std::string("settings"), std::string("apps/a"), std::string("{}"), std::int64_t{-1}).storeResultsTo(rev);
        proxy->callMethod("Put").onInterface(dataInterface).withArguments(std::string("settings"), std::string("apps/b"), std::string("{}"), std::int64_t{-1}).storeResultsTo(rev);

        std::vector<sdbus::Struct<std::string, std::uint64_t>> keys;
        proxy->callMethod("List").onInterface(dataInterface).withArguments(std::string("settings"), std::string("apps/"), std::uint32_t{1}, std::string("")).storeResultsTo(keys);
        check(keys.size() == 1 && std::get<0>(keys[0]) == "apps/a", "Data.List respects prefix and limit");

        keys.clear();
        proxy->callMethod("List").onInterface(dataInterface).withArguments(std::string("settings"), std::string("apps/"), std::uint32_t{10}, std::string("apps/a")).storeResultsTo(keys);
        check(keys.size() == 1 && std::get<0>(keys[0]) == "apps/b", "Data.List paginates with after");

        expectError([&] {
            proxy->callMethod("Delete").onInterface(dataInterface).withArguments(std::string("settings"), std::string("system"), std::int64_t{1});
        },
                    "org.bee.Error.Conflict",
                    "Data.Delete with stale if_rev conflicts");

        proxy->callMethod("Delete").onInterface(dataInterface).withArguments(std::string("settings"), std::string("system"), std::int64_t{2});

        // Per-collection UID ACL check: clock-state is configured read-only for current UID in integration.sh
        expectError([&] {
            proxy->callMethod("Put").onInterface(dataInterface).withArguments(std::string("clock-state"), std::string("k"), std::string("1"), std::int64_t{-1}).storeResultsTo(rev);
        },
                    "org.bee.Error.PermissionDenied",
                    "per-collection ACL denies unauthorized writer UID");

        std::cout << assertions << " store service assertions passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
