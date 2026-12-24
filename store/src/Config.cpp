#include "Config.h"

#include <sstream>
#include <stdexcept>

namespace bee::store
{
namespace
{
std::set<std::uint32_t> parseUidList(const std::string& csv)
{
    std::set<std::uint32_t> uids;
    if (csv.empty())
        return uids;
    std::stringstream ss(csv);
    std::string item;
    while (std::getline(ss, item, ',')) {
        if (!item.empty())
            uids.insert(static_cast<std::uint32_t>(std::stoul(item)));
    }
    return uids;
}
} // namespace

Config parseConfig(int argc, char** argv)
{
    Config args;
    args.fileCollections.emplace("media", FileCollectionConfig{"media"});
    args.dataCollections.insert("settings");
    args.dataCollections.insert("clock-state");

    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        if (i + 1 >= argc)
            throw std::runtime_error("missing value for " + option);
        if (option == "--data-dir") {
            args.dataDirectory = argv[++i];
        }
        else if (option == "--bus") {
            args.bus = argv[++i];
            if (args.bus != "system" && args.bus != "session") {
                throw std::runtime_error("--bus must be system or session");
            }
        }
        else if (option == "--file-quota") {
            const std::string spec = argv[++i];
            const auto p1 = spec.find(':');
            const auto p2 = p1 == std::string::npos ? std::string::npos : spec.find(':', p1 + 1);
            if (p1 == std::string::npos || p2 == std::string::npos) {
                throw std::runtime_error("--file-quota expects collection:max_size:quota");
            }
            FileCollectionConfig configuration;
            configuration.name = spec.substr(0, p1);
            configuration.maxSizeBytes = std::stoull(spec.substr(p1 + 1, p2 - p1 - 1));
            configuration.quotaBytes = std::stoull(spec.substr(p2 + 1));
            args.fileCollections[configuration.name] = configuration;
        }
        else if (option == "--acl") {
            const std::string spec = argv[++i];
            const auto p1 = spec.find(':');
            const auto p2 = p1 == std::string::npos ? std::string::npos : spec.find(':', p1 + 1);
            if (p1 == std::string::npos || p2 == std::string::npos) {
                throw std::runtime_error("--acl expects collection:readers_csv:writers_csv");
            }
            const std::string collection = spec.substr(0, p1);
            CollectionAcl acl;
            acl.readers = parseUidList(spec.substr(p1 + 1, p2 - p1 - 1));
            acl.writers = parseUidList(spec.substr(p2 + 1));
            args.acls[collection] = std::move(acl);
        }
        else {
            throw std::runtime_error("unknown option: " + option);
        }
    }

    if (args.dataDirectory.empty()) {
        throw std::runtime_error(
            "usage: bee-store --data-dir PATH [--bus system|session] [--file-quota COL:MAX:QUOTA] [--acl COL:R:W]");
    }
    return args;
}

} // namespace bee::store
