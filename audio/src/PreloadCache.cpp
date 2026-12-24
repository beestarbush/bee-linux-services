#include "PreloadCache.h"
#include "DbusErrors.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace bee::audio
{
namespace
{
constexpr std::size_t kMaxPreloadHandles = 32;
constexpr std::size_t kMaxPreloadItemBytes = 4U * 1024U * 1024U;
constexpr std::size_t kMaxPreloadCacheBytes = 16U * 1024U * 1024U;
} // namespace

std::string PreloadCache::validateSource(const sdbus::UnixFd& sourceFd)
{
    const int fileDescriptor = sourceFd.get();
    const int flags = fileDescriptor < 0 ? -1 : fcntl(fileDescriptor, F_GETFL);
    if (flags < 0 || (flags & O_PATH) != 0 || (flags & O_ACCMODE) != O_RDONLY) {
        common::failInvalidArgument("source fd must be open read-only");
    }

    struct stat metadata
    {
    };
    if (fstat(fileDescriptor, &metadata) != 0 || !S_ISREG(metadata.st_mode) || metadata.st_size < 0) {
        common::failInvalidArgument("source fd must refer to a regular file");
    }

    return "fd:" + std::to_string(static_cast<std::uint64_t>(metadata.st_ino)) + ":" +
           std::to_string(metadata.st_size);
}

std::uint32_t PreloadCache::preload(const sdbus::UnixFd& sourceFd, std::string& labelOut)
{
    const std::string label = validateSource(sourceFd);
    if (entries_.size() >= kMaxPreloadHandles) {
        common::failBusy("preload handle limit reached");
    }

    const int fileDescriptor = sourceFd.get();
    struct stat metadata
    {
    };
    if (fstat(fileDescriptor, &metadata) != 0 || metadata.st_size < 0) {
        common::failInvalidArgument("cannot stat audio source");
    }

    const auto fileSize = static_cast<std::size_t>(metadata.st_size);
    if (fileSize == 0 || fileSize > kMaxPreloadItemBytes) {
        common::failInvalidArgument("preload source size is outside allowed bounds");
    }
    if (totalBytes_ + fileSize > kMaxPreloadCacheBytes) {
        common::failBusy("preload cache capacity reached");
    }

    auto buffer = std::make_shared<std::vector<std::uint8_t>>(fileSize);
    std::size_t offset = 0;
    while (offset < fileSize) {
        const ssize_t readCount =
            pread(fileDescriptor, buffer->data() + offset, fileSize - offset, static_cast<off_t>(offset));
        if (readCount < 0 && errno == EINTR) {
            continue;
        }
        if (readCount <= 0) {
            common::failInternal("could not read preload source");
        }
        offset += static_cast<std::size_t>(readCount);
    }

    const std::uint32_t handle = nextHandle_++;
    entries_.emplace(handle, PreloadedAsset{label, std::move(buffer)});
    totalBytes_ += fileSize;
    labelOut = label;
    return handle;
}

AudioBytes PreloadCache::find(std::uint32_t handle) const
{
    const auto it = entries_.find(handle);
    if (it == entries_.end()) {
        common::failNotFound("preload handle not found");
    }
    return it->second.bytes;
}

void PreloadCache::unload(std::uint32_t handle)
{
    const auto it = entries_.find(handle);
    if (it == entries_.end()) {
        common::failNotFound("preload handle not found");
    }

    totalBytes_ -= it->second.bytes->size();
    entries_.erase(it);
}

} // namespace bee::audio
