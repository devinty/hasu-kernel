#pragma once
#include "engine.hpp"
#include <sqlite3.h>
#include <set>

struct hasu_workspace {
    uint64_t instance = 0;
    sqlite3 *db = nullptr;
    ~hasu_workspace() { sqlite3_close(db); }
};

namespace hasu {
struct SqlFailure : Failure {
    int code;
    SqlFailure(int code, const char *message) : Failure(HASU_STORAGE, message), code(code & 255) {}
};
void check(sqlite3 *, int);
void exec(sqlite3 *, const char *);
void connect(hasu_workspace &, const char *, int);
void initialize(sqlite3 *, Json *report = nullptr, const Progress &progress = {});
Json maintenance(std::string_view, const Json &, const Progress &);

class Transaction {
    sqlite3 *db;
    bool active = true;
public:
    Transaction(sqlite3 *db, bool write) : db(db) { exec(db, write ? "BEGIN IMMEDIATE" : "BEGIN"); }
    Transaction(const Transaction &) = delete;
    Transaction &operator=(const Transaction &) = delete;
    ~Transaction() {
        if (active)
            sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
    }
    void commit() {
        exec(db, "COMMIT");
        active = false;
    }
};

Json stored_json(const char *, int);
void check_snapshot(const Json &);
void check_lengths(const Json &, const Json &, const Json &);
std::string generation(hasu_workspace &);
Json practice(sqlite3 *, const Json &, const Progress &);

class Statement {
    sqlite3 *db;
    sqlite3_stmt *stmt = nullptr;
public:
    Statement(sqlite3 *db, const char *sql) : db(db) {
        check(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    }
    Statement(const Statement &) = delete;
    Statement &operator=(const Statement &) = delete;
    ~Statement() { sqlite3_finalize(stmt); }
    void bind(int position, const std::string &value) {
        check(db, sqlite3_bind_text64(stmt, position, value.data(), value.size(), SQLITE_TRANSIENT, SQLITE_UTF8));
    }
    void bind(int position, int64_t value) {
        check(db, sqlite3_bind_int64(stmt, position, value));
    }
    bool row() {
        auto code = sqlite3_step(stmt);
        if (code == SQLITE_ROW)
            return true;
        if (code != SQLITE_DONE)
            check(db, code);
        return false;
    }
    void reset() { check(db, sqlite3_reset(stmt)); }
    int64_t integer(int column) { return sqlite3_column_int64(stmt, column); }
    Json json(int column) {
        const auto *data = reinterpret_cast<const char *>(sqlite3_column_text(stmt, column));
        const auto length = sqlite3_column_bytes(stmt, column);
        return stored_json(data, length);
    }
};

template<class Visit>
void scan_bank(sqlite3 *db, const Progress &progress, bool projected, Visit visit) {
    Statement count(db, "SELECT count(*) FROM question WHERE deleted=0");
    count.row();
    auto total = count.integer(0);
    progress.report(0, total);
    Statement read(db, projected ? "SELECT id,projection FROM question WHERE deleted=0 ORDER BY id"
                                 : "SELECT id,payload FROM question WHERE deleted=0 ORDER BY id");
    uint64_t scanned = 0;
    while (read.row()) {
        auto item = read.json(1);
        if (!item.is_object())
            throw Failure(HASU_STORAGE, "invalid question record");
        bool stop = visit(read.integer(0), std::move(item));
        progress.report(++scanned, total);
        if (stop) break;
    }
}

template<class Visit>
void each_attempt(sqlite3 *db, const Progress &progress, Visit visit, bool sequence = false) {
    Statement count(db, "SELECT count(*) FROM session WHERE result IS NOT NULL");
    count.row();
    auto total = count.integer(0);
    progress.report(0, total);
    uint64_t done = 0;
    // State the partial index predicate explicitly. Otherwise SQLite can
    // sort full snapshots in a temporary B-tree. Compare with the independent
    // result count below so missing order keys never hide completed sessions.
    Statement read(db, sequence ?
                       "SELECT id,result,responses,snapshot FROM session WHERE result IS NOT NULL "
                       "AND completion_order IS NOT NULL AND typeof(completion_order)='integer' "
                       "AND completion_order>0 ORDER BY completion_order" :
                       "SELECT id,result,responses,snapshot FROM session WHERE result IS NOT NULL "
                       "ORDER BY json_extract(result,'$.completedAt'),completion_order");
    while (read.row()) {
        auto snapshot = read.json(3);
        check_snapshot(snapshot);
        auto result = read.json(1);
        auto responses = read.json(2);
        auto &rows = snapshot.at("rows");
        check_lengths(result, responses, rows);
        try {
            nonnegative_integer(result.at("completedAt"));
            Json attempt = Json::object();
            attempt["session"] = read.integer(0);
            attempt["result"] = std::move(result);
            attempt["responses"] = std::move(responses);
            attempt["rows"] = std::move(rows);
            visit(std::move(attempt), snapshot.at("items"));
        } catch (const Json::exception &) {
            throw Failure(HASU_STORAGE, "invalid attempt data");
        } catch (const Failure &failure) {
            throw Failure(HASU_STORAGE, failure.what());
        }
        progress.report(++done, total);
    }
    if (done != static_cast<uint64_t>(total))
        throw Failure(HASU_STORAGE, "missing or invalid completion order");
}

struct ScanProgress {
    sqlite3 *db;
    const Progress &progress;
    bool cancelled = false;
    ScanProgress(sqlite3 *db, const Progress &progress) : db(db), progress(progress) {
        if (progress.callback)
            sqlite3_progress_handler(db, 4096, [](void *context) {
                auto &scan = *static_cast<ScanProgress *>(context);
                scan.cancelled = scan.progress.callback(scan.progress.context, 0, 0) != 0;
                return static_cast<int>(scan.cancelled);
            }, this);
    }
    ~ScanProgress() { sqlite3_progress_handler(db, 0, nullptr, nullptr); }
};

Json health(sqlite3 *,const Json &,const Progress &);
void check_schedule(const Json &);
}
