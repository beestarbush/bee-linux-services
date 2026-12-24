#include "Service.h"
#include "DbusErrors.h"
#include "DbusHelper.h"
#include "Time.h"
#include "Version.h"

#include <stdexcept>

namespace bee::notification
{
namespace
{
constexpr auto kPostInterface = "org.bee.Notification.Post";
constexpr auto kReadInterface = "org.bee.Notification.Read";
constexpr auto kManageInterface = "org.bee.Notification.Manage";

int priorityRank(const std::string& priority)
{
    if (priority == "debug")
        return 0;
    if (priority == "info")
        return 1;
    if (priority == "warning")
        return 2;
    if (priority == "error")
        return 3;
    if (priority == "critical")
        return 4;
    return -1;
}
} // namespace

WireItem Service::toWire(const NotificationItem& item)
{
    return WireItem{item.id, item.source, item.priority, item.title, item.body, item.state, item.persistent, item.acknowledged, item.dismissed, item.count, item.updatedAt};
}

Service::Service(sdbus::IConnection& connection, Config config)
    : connection_(connection),
      config_(std::move(config)),
      startedAt_(common::nowUnixSeconds())
{
    if (!std::filesystem::is_directory(config_.dataDirectory)) {
        throw std::runtime_error("notification data directory does not exist: " +
                                 config_.dataDirectory.string());
    }

    repository_ = std::make_unique<NotificationRepository>(config_.dataDirectory / "notifications.db");
    nextId_ = repository_->loadAll(items_);
}

void Service::registerInterfaces(sdbus::IObject& object)
{
    object_ = &object;
    dbusProxy_ = sdbus::createProxy(connection_,
                                    sdbus::ServiceName{common::kDbusServiceName},
                                    sdbus::ObjectPath{common::kDbusObjectPath});

    common::registerCommonInterface(
        object,
        "notification",
        common::kVersion,
        [this] {
            return common::HealthResult{"ok", "", startedAt_};
        },
        [this] {
            return std::vector<common::SelfTestEntry>{
                common::SelfTestEntry{"sqlite-db", repository_->isOpen() ? "ok" : "failed", "wal"},
            };
        });

    object
        .addVTable(sdbus::registerMethod("Post")
                       .withInputParamNames("source", "priority", "title", "body", "options")
                       .withOutputParamNames("id")
                       .implementedAs([this](std::string source,
                                             std::string priority,
                                             std::string title,
                                             std::string body,
                                             std::map<std::string, sdbus::Variant> options) {
                           return post(source, priority, title, body, options);
                       }))
        .forInterface(kPostInterface);

    object
        .addVTable(
            sdbus::registerMethod("Get").withInputParamNames("id").withOutputParamNames("item").implementedAs(
                [this](std::uint32_t id) {
                    return getItem(id);
                }),
            sdbus::registerMethod("List")
                .withInputParamNames("filter")
                .withOutputParamNames("items")
                .implementedAs([this](std::map<std::string, sdbus::Variant> filter) {
                    return listItems(filter);
                }),
            sdbus::registerSignal("Posted").withParameters<std::uint32_t>("id"),
            sdbus::registerSignal("Updated").withParameters<std::uint32_t>("id"))
        .forInterface(kReadInterface);

    object
        .addVTable(sdbus::registerMethod("Acknowledge")
                       .withInputParamNames("id")
                       .implementedAs([this](std::uint32_t id) {
                           manage(id, "ack");
                       }),
                   sdbus::registerMethod("Dismiss")
                       .withInputParamNames("id")
                       .implementedAs([this](std::uint32_t id) {
                           manage(id, "dismiss");
                       }),
                   sdbus::registerMethod("Resolve")
                       .withInputParamNames("id")
                       .implementedAs([this](std::uint32_t id) {
                           manage(id, "resolve");
                       }))
        .forInterface(kManageInterface);
}

void Service::checkSourceAcl(const std::string& source) const
{
    const auto it = config_.sourceAcls.find(source);
    if (it == config_.sourceAcls.end()) {
        return;
    }

    const std::uint32_t uid = common::queryCallerUid(*object_, *dbusProxy_);
    if (!it->second.contains(uid)) {
        common::failPermissionDenied("caller not allowed to post for source: " + source);
    }
}

void Service::pruneExpired()
{
    const auto now = common::nowUnixSeconds();
    for (auto it = items_.begin(); it != items_.end();) {
        if (!it->second.incident && it->second.expiresAt > 0 && now >= it->second.expiresAt) {
            it = items_.erase(it);
        }
        else {
            ++it;
        }
    }
}

std::uint32_t Service::post(const std::string& source,
                            const std::string& priority,
                            const std::string& title,
                            const std::string& body,
                            const std::map<std::string, sdbus::Variant>& options)
{
    if (source.empty() || title.empty() || priorityRank(priority) < 0) {
        common::failInvalidArgument("invalid source, title or priority");
    }

    checkSourceAcl(source);

    bool persistent = false;
    bool incident = false;
    std::uint32_t ttlSeconds = 0;
    std::string dedupKey;
    std::string data;

    for (const auto& [key, value] : options) {
        if (key == "persistent" && value.containsValueOfType<bool>()) {
            persistent = value.get<bool>();
        }
        else if (key == "incident" && value.containsValueOfType<bool>()) {
            incident = value.get<bool>();
        }
        else if (key == "ttl_s" && value.containsValueOfType<std::uint32_t>()) {
            ttlSeconds = value.get<std::uint32_t>();
        }
        else if (key == "dedup_key" && value.containsValueOfType<std::string>()) {
            dedupKey = value.get<std::string>();
        }
        else if (key == "data" && value.containsValueOfType<std::string>()) {
            data = value.get<std::string>();
        }
        else {
            common::failInvalidArgument("unknown or invalid option: " + key);
        }
    }

    pruneExpired();
    const auto now = common::nowUnixSeconds();

    // Deduplicate against an existing *open* item for the same (source, dedup_key).
    // Once Resolve() marks an incident resolved, a subsequent post creates a new item.
    if (!dedupKey.empty()) {
        for (auto& [id, item] : items_) {
            if (item.source == source && item.dedupKey == dedupKey && item.state == "open") {
                item.priority = priority;
                item.title = title;
                item.body = body;
                item.data = data;
                ++item.count;
                item.updatedAt = now;
                repository_->save(item);
                object_->emitSignal("Updated").onInterface(kReadInterface).withArguments(id);
                return id;
            }
        }
    }

    NotificationItem item;
    item.id = nextId_++;
    item.source = source;
    item.priority = priority;
    item.title = title;
    item.body = body;
    item.dedupKey = dedupKey;
    item.data = data;
    item.persistent = persistent;
    item.incident = incident;
    item.updatedAt = now;
    item.expiresAt = (!incident && ttlSeconds > 0) ? (now + ttlSeconds) : 0;

    repository_->save(item);
    const auto id = item.id;
    items_.emplace(id, std::move(item));
    object_->emitSignal("Posted").onInterface(kReadInterface).withArguments(id);
    return id;
}

WireItem Service::getItem(std::uint32_t id)
{
    pruneExpired();
    const auto it = items_.find(id);
    if (it == items_.end()) {
        common::failNotFound("notification id not found");
    }
    return toWire(it->second);
}

std::vector<WireItem> Service::listItems(const std::map<std::string, sdbus::Variant>& filter)
{
    pruneExpired();

    std::string sourceFilter;
    std::string stateFilter;
    int minRank = -1;

    for (const auto& [key, value] : filter) {
        if (key == "source" && value.containsValueOfType<std::string>()) {
            sourceFilter = value.get<std::string>();
        }
        else if (key == "state" && value.containsValueOfType<std::string>()) {
            stateFilter = value.get<std::string>();
        }
        else if (key == "min_priority" && value.containsValueOfType<std::string>()) {
            minRank = priorityRank(value.get<std::string>());
            if (minRank < 0) {
                common::failInvalidArgument("invalid min_priority");
            }
        }
        else {
            common::failInvalidArgument("unknown or invalid filter key: " + key);
        }
    }

    std::vector<WireItem> results;
    for (const auto& [id, item] : items_) {
        if (!sourceFilter.empty() && item.source != sourceFilter)
            continue;
        if (!stateFilter.empty() && item.state != stateFilter)
            continue;
        if (minRank >= 0 && priorityRank(item.priority) < minRank)
            continue;
        results.push_back(toWire(item));
    }
    return results;
}

void Service::manage(std::uint32_t id, const std::string& action)
{
    pruneExpired();
    const auto it = items_.find(id);
    if (it == items_.end()) {
        common::failNotFound("notification id not found");
    }

    auto& item = it->second;
    if (action == "ack")
        item.acknowledged = true;
    else if (action == "dismiss")
        item.dismissed = true;
    else if (action == "resolve")
        item.state = "resolved";

    item.updatedAt = common::nowUnixSeconds();
    repository_->save(item);
    object_->emitSignal("Updated").onInterface(kReadInterface).withArguments(id);
}

} // namespace bee::notification
