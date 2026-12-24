#include "NotificationRepository.h"
#include "DbusErrors.h"

#include <algorithm>
#include <stdexcept>

namespace bee::notification
{

NotificationRepository::NotificationRepository(const std::filesystem::path& databasePath)
{
    if (sqlite3_open(databasePath.c_str(), &database_) != SQLITE_OK) {
        throw std::runtime_error("cannot open notification database");
    }

    execSql("PRAGMA journal_mode = WAL;");
    execSql("PRAGMA synchronous = FULL;");
    execSql("CREATE TABLE IF NOT EXISTS notifications ("
            "id INTEGER PRIMARY KEY, source TEXT NOT NULL, priority TEXT NOT NULL,"
            "title TEXT NOT NULL, body TEXT NOT NULL, state TEXT NOT NULL,"
            "dedup_key TEXT NOT NULL, data TEXT NOT NULL, incident INTEGER NOT NULL,"
            "acknowledged INTEGER NOT NULL, dismissed INTEGER NOT NULL,"
            "count INTEGER NOT NULL, updated_at INTEGER NOT NULL);");
}

NotificationRepository::~NotificationRepository()
{
    if (database_) {
        sqlite3_close(database_);
    }
}

void NotificationRepository::execSql(const char* sql)
{
    char* errorMessage = nullptr;
    if (sqlite3_exec(database_, sql, nullptr, nullptr, &errorMessage) != SQLITE_OK) {
        const std::string message = errorMessage ? errorMessage : "sqlite error";
        sqlite3_free(errorMessage);
        throw std::runtime_error(message);
    }
}

NotificationRepository::Statement NotificationRepository::prepare(const char* sql) const
{
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(database_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        common::failInternal(sqlite3_errmsg(database_));
    }
    return Statement{raw};
}

std::uint32_t NotificationRepository::loadAll(std::map<std::uint32_t, NotificationItem>& items) const
{
    std::uint32_t nextId = 1;
    auto statement = prepare(
        "SELECT id, source, priority, title, body, state, dedup_key, data, "
        "incident, acknowledged, dismissed, count, updated_at FROM notifications ORDER BY id ASC;");

    while (sqlite3_step(statement.get()) == SQLITE_ROW) {
        NotificationItem item;
        item.id = static_cast<std::uint32_t>(sqlite3_column_int64(statement.get(), 0));
        item.source = reinterpret_cast<const char*>(sqlite3_column_text(statement.get(), 1));
        item.priority = reinterpret_cast<const char*>(sqlite3_column_text(statement.get(), 2));
        item.title = reinterpret_cast<const char*>(sqlite3_column_text(statement.get(), 3));
        item.body = reinterpret_cast<const char*>(sqlite3_column_text(statement.get(), 4));
        item.state = reinterpret_cast<const char*>(sqlite3_column_text(statement.get(), 5));
        item.dedupKey = reinterpret_cast<const char*>(sqlite3_column_text(statement.get(), 6));
        item.data = reinterpret_cast<const char*>(sqlite3_column_text(statement.get(), 7));
        item.persistent = true;
        item.incident = sqlite3_column_int(statement.get(), 8) != 0;
        item.acknowledged = sqlite3_column_int(statement.get(), 9) != 0;
        item.dismissed = sqlite3_column_int(statement.get(), 10) != 0;
        item.count = static_cast<std::uint32_t>(sqlite3_column_int64(statement.get(), 11));
        item.updatedAt = static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 12));

        nextId = std::max(nextId, item.id + 1);
        items.emplace(item.id, std::move(item));
    }

    return nextId;
}

void NotificationRepository::save(const NotificationItem& item)
{
    if (!item.persistent) {
        return;
    }

    auto statement = prepare(
        "INSERT INTO notifications(id, source, priority, title, body, state, dedup_key, data, "
        "incident, acknowledged, dismissed, count, updated_at) "
        "VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13) "
        "ON CONFLICT(id) DO UPDATE SET priority=excluded.priority, title=excluded.title, "
        "body=excluded.body, state=excluded.state, data=excluded.data, "
        "acknowledged=excluded.acknowledged, dismissed=excluded.dismissed, "
        "count=excluded.count, updated_at=excluded.updated_at;");

    sqlite3_bind_int64(statement.get(), 1, item.id);
    sqlite3_bind_text(statement.get(), 2, item.source.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 3, item.priority.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 4, item.title.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 5, item.body.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 6, item.state.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 7, item.dedupKey.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 8, item.data.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(statement.get(), 9, item.incident ? 1 : 0);
    sqlite3_bind_int(statement.get(), 10, item.acknowledged ? 1 : 0);
    sqlite3_bind_int(statement.get(), 11, item.dismissed ? 1 : 0);
    sqlite3_bind_int64(statement.get(), 12, item.count);
    sqlite3_bind_int64(statement.get(), 13, static_cast<sqlite3_int64>(item.updatedAt));

    if (sqlite3_step(statement.get()) != SQLITE_DONE) {
        common::failInternal(sqlite3_errmsg(database_));
    }
}

} // namespace bee::notification
