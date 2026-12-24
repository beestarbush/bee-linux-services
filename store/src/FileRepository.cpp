#include "FileRepository.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace bee::store
{
namespace
{
constexpr std::size_t kMaxFilenameLength = 128;

[[noreturn]] void fail(const char* name, const std::string& detail)
{
    throw sdbus::Error(sdbus::Error::Name{name}, detail);
}
} // namespace

FileRepository::FileRepository(std::filesystem::path filesRoot,
                               const std::map<std::string, FileCollectionConfig>& collections)
    : filesRoot_(std::move(filesRoot))
{
    std::filesystem::create_directories(filesRoot_);
    for (const auto& [name, configuration] : collections) {
        const auto collectionDirectory = filesRoot_ / name;
        std::filesystem::create_directories(collectionDirectory);
        cleanupAbandonedTemps(collectionDirectory);
    }
}

void FileRepository::validateFileName(const std::string& name)
{
    if (name.empty() || name.size() > kMaxFilenameLength ||
        name == "." || name == ".." || name.starts_with(".tmp-")) {
        fail("org.bee.Error.InvalidArgument", "invalid filename");
    }
    for (unsigned char channel : name) {
        if (channel < 0x20 || channel == '/' || channel == '\\') {
            fail("org.bee.Error.InvalidArgument", "filename contains forbidden characters");
        }
    }
}

void FileRepository::cleanupAbandonedTemps(const std::filesystem::path& directory)
{
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().filename().string().starts_with(".tmp-")) {
            std::error_code ec;
            std::filesystem::remove(entry.path(), ec);
        }
    }
}

void FileRepository::syncDirectory(const std::filesystem::path& directory)
{
    const int fd = open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        fail("org.bee.Error.Internal", "cannot open directory for sync");
    const int rc = fsync(fd);
    close(fd);
    if (rc != 0)
        fail("org.bee.Error.Internal", "cannot sync directory");
}

std::string FileRepository::lowercaseExtension(const std::string& filename)
{
    const auto dot = filename.rfind('.');
    if (dot == std::string::npos || dot + 1 >= filename.size())
        return {};
    std::string ext = filename.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
}

std::vector<FileEntry> FileRepository::list(const std::string& collection, const std::string& filter) const
{
    const auto directory = filesRoot_ / collection;
    std::vector<FileEntry> entries;
    for (const auto& item : std::filesystem::directory_iterator(directory)) {
        if (!item.is_regular_file())
            continue;
        const std::string name = item.path().filename().string();
        if (name.starts_with(".tmp-"))
            continue;
        if (!filter.empty() && name.find(filter) == std::string::npos)
            continue;
        struct stat st
        {
        };
        if (stat(item.path().c_str(), &st) != 0)
            continue;
        entries.emplace_back(name, static_cast<std::uint64_t>(st.st_size), static_cast<std::uint64_t>(st.st_mtime), lowercaseExtension(name));
    }
    std::sort(entries.begin(), entries.end(), [](const FileEntry& a, const FileEntry& b) {
        return std::get<0>(a) < std::get<0>(b);
    });
    return entries;
}

std::tuple<std::string, std::uint64_t> FileRepository::put(const FileCollectionConfig& configuration,
                                                           const std::string& name,
                                                           const sdbus::UnixFd& sourceFd,
                                                           bool overwrite)
{
    validateFileName(name);
    const std::string ext = lowercaseExtension(name);
    if (!configuration.allowedTypes.contains(ext))
        fail("org.bee.Error.InvalidArgument", "disallowed file type: " + ext);

    const int fd = sourceFd.get();
    const int flags = fd < 0 ? -1 : fcntl(fd, F_GETFL);
    if (flags < 0 || (flags & O_PATH) != 0 || ((flags & O_ACCMODE) != O_RDONLY && (flags & O_ACCMODE) != O_RDWR)) {
        fail("org.bee.Error.InvalidArgument", "source fd must be readable");
    }
    struct stat st
    {
    };
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        fail("org.bee.Error.InvalidArgument", "source fd must refer to a regular file");
    }

    const auto directory = filesRoot_ / configuration.name;
    const auto destination = directory / name;
    std::uint64_t existingTargetSize = 0;
    if (std::filesystem::exists(destination)) {
        if (!overwrite)
            fail("org.bee.Error.Conflict", "file already exists: " + name);
        existingTargetSize = std::filesystem::file_size(destination);
    }

    std::uint64_t usedBytes = 0;
    for (const auto& item : std::filesystem::directory_iterator(directory)) {
        if (item.is_regular_file() && !item.path().filename().string().starts_with(".tmp-")) {
            usedBytes += item.file_size();
        }
    }

    // Atomic durability protocol: copy bytes into a sibling temp file, fsync file,
    // atomically rename over target, then fsync parent directory so power loss never
    // leaves a half-written file. Abandoned .tmp-* files are removed on startup.
    const auto tempPath = directory / (".tmp-" + std::to_string(getpid()) + "-" + std::to_string(++tempSeq_));
    const int outFd = open(tempPath.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (outFd < 0)
        fail("org.bee.Error.Internal", "cannot create temporary file");

    auto removeTemp = [&tempPath]() noexcept {
        std::error_code ec;
        std::filesystem::remove(tempPath, ec);
    };

    std::uint64_t totalCopied = 0;
    char buffer[16384];
    off_t readOffset = 0;
    for (;;) {
        const ssize_t n = pread(fd, buffer, sizeof(buffer), readOffset);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            close(outFd);
            removeTemp();
            fail("org.bee.Error.Internal", "failed reading source fd");
        }
        if (n == 0)
            break;
        readOffset += n;
        totalCopied += static_cast<std::uint64_t>(n);
        if (totalCopied > configuration.maxSizeBytes) {
            close(outFd);
            removeTemp();
            fail("org.bee.Error.InvalidArgument", "file exceeds collection max_size");
        }
        if (usedBytes - existingTargetSize + totalCopied > configuration.quotaBytes) {
            close(outFd);
            removeTemp();
            fail("org.bee.Error.Busy", "file exceeds collection quota");
        }
        std::size_t written = 0;
        while (written < static_cast<std::size_t>(n)) {
            const ssize_t w = write(outFd, buffer + written, static_cast<std::size_t>(n) - written);
            if (w < 0 && errno == EINTR)
                continue;
            if (w <= 0) {
                close(outFd);
                removeTemp();
                fail("org.bee.Error.Internal", "failed writing temporary file");
            }
            written += static_cast<std::size_t>(w);
        }
    }

    if (fsync(outFd) != 0 || close(outFd) != 0) {
        removeTemp();
        fail("org.bee.Error.Internal", "failed syncing temporary file");
    }
    if (std::rename(tempPath.c_str(), destination.c_str()) != 0) {
        removeTemp();
        fail("org.bee.Error.Internal", "failed atomic rename");
    }
    syncDirectory(directory);
    return {name, totalCopied};
}

sdbus::UnixFd FileRepository::openReadOnly(const std::string& collection, const std::string& name) const
{
    validateFileName(name);
    const auto path = filesRoot_ / collection / name;
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT)
            fail("org.bee.Error.NotFound", "file not found: " + name);
        fail("org.bee.Error.Internal", "cannot open file");
    }
    return sdbus::UnixFd(fd, sdbus::adopt_fd);
}

void FileRepository::remove(const std::string& collection, const std::string& name)
{
    validateFileName(name);
    const auto directory = filesRoot_ / collection;
    const auto path = directory / name;
    if (unlink(path.c_str()) != 0) {
        if (errno == ENOENT)
            fail("org.bee.Error.NotFound", "file not found: " + name);
        fail("org.bee.Error.Internal", "cannot delete file");
    }
    syncDirectory(directory);
}

} // namespace bee::store
