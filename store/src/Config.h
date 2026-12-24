#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>

namespace bee::store
{

struct FileCollectionConfig
{
    std::string name;
    std::uint64_t maxSizeBytes = 10ULL * 1024ULL * 1024ULL;
    std::uint64_t quotaBytes = 64ULL * 1024ULL * 1024ULL;
    std::set<std::string> allowedTypes{"png", "jpg", "jpeg", "gif", "svg", "mp3", "wav"};
};

struct CollectionAcl
{
    std::set<std::uint32_t> readers;
    std::set<std::uint32_t> writers;
};

struct Config
{
    std::filesystem::path dataDirectory;
    std::string bus = "system";
    std::map<std::string, FileCollectionConfig> fileCollections;
    std::set<std::string> dataCollections;
    std::map<std::string, CollectionAcl> acls;
};

Config parseConfig(int argc, char** argv);

} // namespace bee::store
