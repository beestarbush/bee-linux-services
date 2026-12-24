#pragma once

#include "Config.h"

#include <sdbus-c++/sdbus-c++.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <tuple>
#include <vector>

namespace bee::store
{

using FileEntry = sdbus::Struct<std::string, std::uint64_t, std::uint64_t, std::string>;

class FileRepository
{
  public:
    FileRepository(std::filesystem::path filesRoot,
                   const std::map<std::string, FileCollectionConfig>& collections);

    std::vector<FileEntry> list(const std::string& collection, const std::string& filter) const;
    std::tuple<std::string, std::uint64_t> put(const FileCollectionConfig& configuration,
                                               const std::string& name,
                                               const sdbus::UnixFd& sourceFd,
                                               bool overwrite);
    sdbus::UnixFd openReadOnly(const std::string& collection, const std::string& name) const;
    void remove(const std::string& collection, const std::string& name);

  private:
    static void validateFileName(const std::string& name);
    static void cleanupAbandonedTemps(const std::filesystem::path& directory);
    static void syncDirectory(const std::filesystem::path& directory);
    static std::string lowercaseExtension(const std::string& filename);

    std::filesystem::path filesRoot_;
    std::uint64_t tempSeq_ = 0;
};

} // namespace bee::store
