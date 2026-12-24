#include "Service.h"
#include "DbusErrors.h"
#include "DbusHelper.h"
#include "Time.h"
#include "Version.h"

#include <stdexcept>
#include <vector>

namespace bee::store
{
namespace
{
constexpr auto kFilesInterface = "org.bee.Store.Files";
constexpr auto kDataInterface = "org.bee.Store.Data";
} // namespace

Service::Service(sdbus::IConnection& connection, Config config)
    : connection_(connection),
      config_(std::move(config)),
      startedAt_(common::nowUnixSeconds())
{
    std::error_code ec;
    if (!std::filesystem::is_directory(config_.dataDirectory, ec) || ec) {
        throw std::runtime_error("data directory does not exist: " + config_.dataDirectory.string());
    }

    files_ = std::make_unique<FileRepository>(config_.dataDirectory / "files", config_.fileCollections);
    data_ = std::make_unique<DataRepository>(config_.dataDirectory / "store.db");
}

void Service::registerInterfaces(sdbus::IObject& object)
{
    object_ = &object;
    dbusProxy_ = sdbus::createProxy(connection_,
                                    sdbus::ServiceName{common::kDbusServiceName},
                                    sdbus::ObjectPath{common::kDbusObjectPath});

    common::registerCommonInterface(
        object,
        "store",
        common::kVersion,
        [this] {
            return common::HealthResult{"ok", "", startedAt_};
        },
        [this] {
            return std::vector<common::SelfTestEntry>{
                common::SelfTestEntry{"data-dir", std::filesystem::is_directory(config_.dataDirectory) ? "ok" : "failed", config_.dataDirectory.string()},
                common::SelfTestEntry{"sqlite-db", data_->isOpen() ? "ok" : "failed", "wal"},
            };
        });

    object.addVTable(
              sdbus::registerMethod("List")
                  .withInputParamNames("collection", "filter")
                  .withOutputParamNames("files")
                  .implementedAs([this](std::string collection, std::string filter) {
                      requireFileCollection(collection, false);
                      return files_->list(collection, filter);
                  }),
              sdbus::registerMethod("Put")
                  .withInputParamNames("collection", "name", "fd", "overwrite")
                  .withOutputParamNames("name", "size")
                  .implementedAs([this](std::string collection, std::string name, sdbus::UnixFd fd, bool overwrite) {
                      const auto& configuration = requireFileCollection(collection, true);
                      auto res = files_->put(configuration, name, fd, overwrite);
                      object_->emitSignal("Changed").onInterface(kFilesInterface).withArguments(collection, name);
                      return res;
                  }),
              sdbus::registerMethod("Open")
                  .withInputParamNames("collection", "name")
                  .withOutputParamNames("fd")
                  .implementedAs([this](std::string collection, std::string name) {
                      requireFileCollection(collection, false);
                      return files_->openReadOnly(collection, name);
                  }),
              sdbus::registerMethod("Delete")
                  .withInputParamNames("collection", "name")
                  .implementedAs([this](std::string collection, std::string name) {
                      requireFileCollection(collection, true);
                      files_->remove(collection, name);
                      object_->emitSignal("Changed").onInterface(kFilesInterface).withArguments(collection, name);
                  }),
              sdbus::registerSignal("Changed").withParameters<std::string, std::string>("collection", "name"))
        .forInterface(kFilesInterface);

    object.addVTable(
              sdbus::registerMethod("Get")
                  .withInputParamNames("collection", "key")
                  .withOutputParamNames("rev", "value")
                  .implementedAs([this](std::string collection, std::string key) {
                      requireDataCollection(collection, false);
                      return data_->get(collection, key);
                  }),
              sdbus::registerMethod("Put")
                  .withInputParamNames("collection", "key", "value", "if_rev")
                  .withOutputParamNames("rev")
                  .implementedAs([this](std::string collection, std::string key, std::string value, std::int64_t ifRev) {
                      requireDataCollection(collection, true);
                      const auto rev = data_->put(collection, key, value, ifRev);
                      object_->emitSignal("Changed").onInterface(kDataInterface).withArguments(collection, key);
                      return rev;
                  }),
              sdbus::registerMethod("Delete")
                  .withInputParamNames("collection", "key", "if_rev")
                  .implementedAs([this](std::string collection, std::string key, std::int64_t ifRev) {
                      requireDataCollection(collection, true);
                      data_->remove(collection, key, ifRev);
                      object_->emitSignal("Changed").onInterface(kDataInterface).withArguments(collection, key);
                  }),
              sdbus::registerMethod("List")
                  .withInputParamNames("collection", "prefix", "limit", "after")
                  .withOutputParamNames("keys")
                  .implementedAs([this](std::string collection, std::string prefix, std::uint32_t limit, std::string after) {
                      requireDataCollection(collection, false);
                      return data_->list(collection, prefix, limit, after);
                  }),
              sdbus::registerSignal("Changed").withParameters<std::string, std::string>("collection", "key"))
        .forInterface(kDataInterface);
}

std::uint32_t Service::currentCallerUid() const
{
    if (!object_) {
        common::failInternal("no active object");
    }

    return common::queryCallerUid(*object_, *dbusProxy_);
}

void Service::checkAcl(const std::string& collection, bool write) const
{
    const auto aclIt = config_.acls.find(collection);
    if (aclIt == config_.acls.end()) {
        return;
    }

    const std::uint32_t uid = currentCallerUid();
    const auto& allowed = write ? aclIt->second.writers : aclIt->second.readers;
    if (!allowed.contains(uid)) {
        common::failPermissionDenied("caller uid " + std::to_string(uid) +
                                     " is not authorized for collection " + collection);
    }
}

const FileCollectionConfig& Service::requireFileCollection(const std::string& collection, bool write) const
{
    const auto it = config_.fileCollections.find(collection);
    if (it == config_.fileCollections.end()) {
        common::failNotFound("unknown file collection: " + collection);
    }

    checkAcl(collection, write);
    return it->second;
}

void Service::requireDataCollection(const std::string& collection, bool write) const
{
    if (!config_.dataCollections.contains(collection)) {
        common::failNotFound("unknown data collection: " + collection);
    }

    checkAcl(collection, write);
}

} // namespace bee::store
