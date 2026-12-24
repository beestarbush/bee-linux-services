#pragma once

#include "NotificationRepository.h"

#include <sdbus-c++/sdbus-c++.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace bee::notification
{

struct Config
{
    std::filesystem::path dataDirectory;
    std::string bus = "system";
    std::size_t maxItems = 500;
    std::map<std::string, std::set<std::uint32_t>> sourceAcls;
};

using WireItem = sdbus::Struct<std::uint32_t,
                               std::string,
                               std::string,
                               std::string,
                               std::string,
                               std::string,
                               bool,
                               bool,
                               bool,
                               std::uint32_t,
                               std::uint64_t>;

class Service
{
  public:
    Service(sdbus::IConnection& connection, Config config);

    void registerInterfaces(sdbus::IObject& object);

  private:
    static WireItem toWire(const NotificationItem& item);
    void checkSourceAcl(const std::string& source) const;
    void pruneExpired();

    std::uint32_t post(const std::string& source,
                       const std::string& priority,
                       const std::string& title,
                       const std::string& body,
                       const std::map<std::string, sdbus::Variant>& options);
    WireItem getItem(std::uint32_t id);
    std::vector<WireItem> listItems(const std::map<std::string, sdbus::Variant>& filter);
    void manage(std::uint32_t id, const std::string& action);

    sdbus::IConnection& connection_;
    Config config_;
    std::unique_ptr<NotificationRepository> repository_;
    sdbus::IObject* object_ = nullptr;
    std::unique_ptr<sdbus::IProxy> dbusProxy_;
    std::uint64_t startedAt_;
    std::uint32_t nextId_ = 1;
    std::map<std::uint32_t, NotificationItem> items_;
};

} // namespace bee::notification
