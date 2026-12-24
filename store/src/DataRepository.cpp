#include "DataRepository.h"

#include <chrono>
#include <optional>
#include <stdexcept>

namespace bee::store
{
namespace
{
constexpr std::uint32_t kMaxListLimit = 256;
constexpr std::size_t kMaxDataValueBytes = 1024U * 1024U;
constexpr std::size_t kMaxKeyLength = 256;

[[noreturn]] void fail(const char* name, const std::string& detail)
{
    throw sdbus::Error(sdbus::Error::Name{name}, detail);
}
} // namespace

DataRepository::DataRepository(const std::filesystem::path& databasePath)
{
    if (sqlite3_open(databasePath.c_str(), &database_) != SQLITE_OK) {
        const std::string message = database_ ? sqlite3_errmsg(database_) : "out of memory";
        throw std::runtime_error("cannot open sqlite database: " + message);
    }
    execSql("PRAGMA journal_mode = WAL;");
    execSql("PRAGMA synchronous = FULL;");
    execSql("CREATE TABLE IF NOT EXISTS records ("
            "collection TEXT NOT NULL,"
            "key TEXT NOT NULL,"
            "rev INTEGER NOT NULL,"
            "value TEXT NOT NULL,"
            "updated_at INTEGER NOT NULL,"
            "PRIMARY KEY(collection, key));");
}

DataRepository::~DataRepository()
{
    if (database_)
        sqlite3_close(database_);
}

void DataRepository::validateKey(const std::string& key)
{
    if (key.empty() || key.size() > kMaxKeyLength)
        fail("org.bee.Error.InvalidArgument", "invalid data key");
    for (unsigned char channel : key) {
        if (channel < 0x20)
            fail("org.bee.Error.InvalidArgument", "data key contains control characters");
    }
}

void DataRepository::execSql(const char* sql)
{
    char* errorMessage = nullptr;
    if (sqlite3_exec(database_, sql, nullptr, nullptr, &errorMessage) != SQLITE_OK) {
        const std::string message = errorMessage ? errorMessage : "sqlite error";
        sqlite3_free(errorMessage);
        throw std::runtime_error(message);
    }
}

DataRepository::Statement DataRepository::prepare(const char* sql) const
{
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(database_, sql, -1, &raw, nullptr) != SQLITE_OK) {
        fail("org.bee.Error.Internal", sqlite3_errmsg(database_));
    }
    return Statement{raw};
}

std::tuple<std::uint64_t, std::string> DataRepository::get(const std::string& collection,
                                                           const std::string& key) const
{
    validateKey(key);
    auto statement = prepare("SELECT rev, value FROM records WHERE collection = ?1 AND key = ?2;");
    sqlite3_bind_text(statement.get(), 1, collection.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 2, key.c_str(), -1, SQLITE_TRANSIENT);
    const int rc = sqlite3_step(statement.get());
    if (rc == SQLITE_DONE)
        fail("org.bee.Error.NotFound", "key not found: " + key);
    if (rc != SQLITE_ROW)
        fail("org.bee.Error.Internal", sqlite3_errmsg(database_));
    const auto rev = static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 0));
    const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(statement.get(), 1));
    return {rev, text ? std::string(text) : std::string{}};
}

std::uint64_t DataRepository::put(const std::string& collection, const std::string& key, const std::string& value, std::int64_t ifRev)
{
    validateKey(key);
    if (value.size() > kMaxDataValueBytes)
        fail("org.bee.Error.InvalidArgument", "value exceeds maximum size");
    if (ifRev < kUnconditionalRev)
        fail("org.bee.Error.InvalidArgument", "if_rev must be >= -1");

    execSql("BEGIN IMMEDIATE;");
    bool committed = false;
    auto rollback = [&]() noexcept {
        if (!committed)
            sqlite3_exec(database_, "ROLLBACK;", nullptr, nullptr, nullptr);
    };

    try {
        std::optional<std::uint64_t> currentRev;
        {
            auto select = prepare("SELECT rev FROM records WHERE collection = ?1 AND key = ?2;");
            sqlite3_bind_text(select.get(), 1, collection.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(select.get(), 2, key.c_str(), -1, SQLITE_TRANSIENT);
            const int rc = sqlite3_step(select.get());
            if (rc == SQLITE_ROW)
                currentRev = static_cast<std::uint64_t>(sqlite3_column_int64(select.get(), 0));
            else if (rc != SQLITE_DONE)
                fail("org.bee.Error.Internal", sqlite3_errmsg(database_));
        }

        if (ifRev == kCreateOnlyRev && currentRev.has_value()) {
            fail("org.bee.Error.Conflict", "key already exists at rev " + std::to_string(*currentRev));
        }
        if (ifRev > kCreateOnlyRev && (!currentRev.has_value() || *currentRev != static_cast<std::uint64_t>(ifRev))) {
            fail("org.bee.Error.Conflict", "revision mismatch");
        }

        const std::uint64_t nextRev = currentRev.has_value() ? (*currentRev + 1) : 1;
        const auto now = static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                                                       std::chrono::system_clock::now().time_since_epoch())
                                                       .count());
        auto upsert = prepare(
            "INSERT INTO records(collection, key, rev, value, updated_at) VALUES(?1, ?2, ?3, ?4, ?5) "
            "ON CONFLICT(collection, key) DO UPDATE SET rev = excluded.rev, value = excluded.value, updated_at = excluded.updated_at;");
        sqlite3_bind_text(upsert.get(), 1, collection.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(upsert.get(), 2, key.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(upsert.get(), 3, static_cast<sqlite3_int64>(nextRev));
        sqlite3_bind_text(upsert.get(), 4, value.c_str(), static_cast<int>(value.size()), SQLITE_TRANSIENT);
        sqlite3_bind_int64(upsert.get(), 5, now);
        if (sqlite3_step(upsert.get()) != SQLITE_DONE)
            fail("org.bee.Error.Internal", sqlite3_errmsg(database_));

        execSql("COMMIT;");
        committed = true;
        return nextRev;
    } catch (...) {
        rollback();
        throw;
    }
}

void DataRepository::remove(const std::string& collection, const std::string& key, std::int64_t ifRev)
{
    validateKey(key);
    if (ifRev < -1)
        fail("org.bee.Error.InvalidArgument", "if_rev must be >= -1");

    execSql("BEGIN IMMEDIATE;");
    bool committed = false;
    auto rollback = [&]() noexcept {
        if (!committed)
            sqlite3_exec(database_, "ROLLBACK;", nullptr, nullptr, nullptr);
    };

    try {
        std::optional<std::uint64_t> currentRev;
        {
            auto select = prepare("SELECT rev FROM records WHERE collection = ?1 AND key = ?2;");
            sqlite3_bind_text(select.get(), 1, collection.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(select.get(), 2, key.c_str(), -1, SQLITE_TRANSIENT);
            const int rc = sqlite3_step(select.get());
            if (rc == SQLITE_ROW)
                currentRev = static_cast<std::uint64_t>(sqlite3_column_int64(select.get(), 0));
            else if (rc != SQLITE_DONE)
                fail("org.bee.Error.Internal", sqlite3_errmsg(database_));
        }
        if (!currentRev.has_value())
            fail("org.bee.Error.NotFound", "key not found: " + key);
        if (ifRev >= 0 && *currentRev != static_cast<std::uint64_t>(ifRev)) {
            fail("org.bee.Error.Conflict", "revision mismatch");
        }

        auto deleteStatement = prepare("DELETE FROM records WHERE collection = ?1 AND key = ?2;");
        sqlite3_bind_text(deleteStatement.get(), 1, collection.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(deleteStatement.get(), 2, key.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(deleteStatement.get()) != SQLITE_DONE)
            fail("org.bee.Error.Internal", sqlite3_errmsg(database_));

        execSql("COMMIT;");
        committed = true;
    } catch (...) {
        rollback();
        throw;
    }
}

std::vector<sdbus::Struct<std::string, std::uint64_t>> DataRepository::list(
    const std::string& collection,
    const std::string& prefix,
    std::uint32_t limit,
    const std::string& after) const
{
    const std::uint32_t capped = (limit == 0 || limit > kMaxListLimit) ? kMaxListLimit : limit;
    auto statement = prepare(
        "SELECT key, rev FROM records "
        "WHERE collection = ?1 AND key > ?2 AND (?3 = '' OR substr(key, 1, length(?3)) = ?3) "
        "ORDER BY key ASC LIMIT ?4;");
    sqlite3_bind_text(statement.get(), 1, collection.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 2, after.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement.get(), 3, prefix.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(statement.get(), 4, static_cast<sqlite3_int64>(capped));

    std::vector<sdbus::Struct<std::string, std::uint64_t>> out;
    for (;;) {
        const int rc = sqlite3_step(statement.get());
        if (rc == SQLITE_DONE)
            break;
        if (rc != SQLITE_ROW)
            fail("org.bee.Error.Internal", sqlite3_errmsg(database_));
        const auto* k = reinterpret_cast<const char*>(sqlite3_column_text(statement.get(), 0));
        out.emplace_back(k ? std::string(k) : std::string{},
                         static_cast<std::uint64_t>(sqlite3_column_int64(statement.get(), 1)));
    }
    return out;
}

} // namespace bee::store
