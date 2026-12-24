#pragma once

#include <sdbus-c++/sdbus-c++.h>
#include <sqlite3.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace bee::store
{

// SQLite WAL key-value store with optimistic concurrency via per-record revisions.
// if_rev semantics:
//   kUnconditionalRev (-1): overwrite or create unconditionally
//   kCreateOnlyRev    ( 0): succeed only if the key does not exist (else Conflict)
//   > 0                   : succeed only if current revision matches (else Conflict)
class DataRepository
{
  public:
    static constexpr std::int64_t kUnconditionalRev = -1;
    static constexpr std::int64_t kCreateOnlyRev = 0;

    explicit DataRepository(const std::filesystem::path& databasePath);
    ~DataRepository();

    DataRepository(const DataRepository&) = delete;
    DataRepository& operator=(const DataRepository&) = delete;

    bool isOpen() const
    {
        return database_ != nullptr;
    }

    std::tuple<std::uint64_t, std::string> get(const std::string& collection, const std::string& key) const;
    std::uint64_t put(const std::string& collection, const std::string& key, const std::string& value, std::int64_t ifRev);
    void remove(const std::string& collection, const std::string& key, std::int64_t ifRev);
    std::vector<sdbus::Struct<std::string, std::uint64_t>> list(const std::string& collection,
                                                                const std::string& prefix,
                                                                std::uint32_t limit,
                                                                const std::string& after) const;

  private:
    struct StatementCloser
    {
        void operator()(sqlite3_stmt* statement) const
        {
            if (statement)
                sqlite3_finalize(statement);
        }
    };
    using Statement = std::unique_ptr<sqlite3_stmt, StatementCloser>;

    static void validateKey(const std::string& key);
    void execSql(const char* sql);
    Statement prepare(const char* sql) const;

    sqlite3* database_ = nullptr;
};

} // namespace bee::store
