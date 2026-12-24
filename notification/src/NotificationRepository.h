#pragma once

#include <sqlite3.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>

namespace bee::notification
{

struct NotificationItem
{
    std::uint32_t id = 0;
    std::string source;
    std::string priority;
    std::string title;
    std::string body;
    std::string state = "open";
    std::string dedupKey;
    std::string data;
    bool persistent = false;
    bool incident = false;
    bool acknowledged = false;
    bool dismissed = false;
    std::uint32_t count = 1;
    std::uint64_t updatedAt = 0;
    std::uint64_t expiresAt = 0;
};

// Owns the SQLite WAL database for persistent notifications and incident history.
class NotificationRepository
{
  public:
    explicit NotificationRepository(const std::filesystem::path& databasePath);
    ~NotificationRepository();

    NotificationRepository(const NotificationRepository&) = delete;
    NotificationRepository& operator=(const NotificationRepository&) = delete;

    bool isOpen() const
    {
        return database_ != nullptr;
    }

    std::uint32_t loadAll(std::map<std::uint32_t, NotificationItem>& items) const;
    void save(const NotificationItem& item);

  private:
    struct StatementCloser
    {
        void operator()(sqlite3_stmt* statement) const
        {
            if (statement) {
                sqlite3_finalize(statement);
            }
        }
    };
    using Statement = std::unique_ptr<sqlite3_stmt, StatementCloser>;

    void execSql(const char* sql);
    Statement prepare(const char* sql) const;

    sqlite3* database_ = nullptr;
};

} // namespace bee::notification
