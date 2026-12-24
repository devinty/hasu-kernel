#include "storage.hpp"
#include <chrono>
#include <cstdio>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <memory>
#if defined(__linux__)
#include <fcntl.h>
#include <stdio.h>
#endif

namespace hasu {
namespace fs = std::filesystem;

void check_layout(sqlite3 *db, int64_t schema) {
    Statement constraints(db, R"(
        SELECT EXISTS(SELECT 1 FROM pragma_table_info('question') WHERE name='id' AND pk=1)
           AND EXISTS(SELECT 1 FROM pragma_table_info('session') WHERE name='id' AND pk=1)
           AND EXISTS(SELECT 1 FROM pragma_table_info('profile') WHERE name='id' AND pk=1)
           AND EXISTS(SELECT 1 FROM pragma_table_info('review') WHERE name='question' AND pk=1)
           AND EXISTS(SELECT 1 FROM pragma_foreign_key_list('review')
                      WHERE "table"='question' AND "from"='question' AND "to"='id')
           AND (SELECT count(DISTINCT "from") FROM pragma_foreign_key_list('concept')
                WHERE "table"='question' AND "from" IN ('first','second') AND "to"='id')=2
    )");
    if (!constraints.row() || !constraints.integer(0))
        throw Failure(HASU_STORAGE, "missing workspace key constraints");
    Statement questions(db, "SELECT id,payload,projection,context FROM question LIMIT 0");
    Statement profiles(db, "SELECT id,payload FROM profile LIMIT 0");
    Statement sessions(db, "SELECT id,snapshot,result,responses FROM session LIMIT 0");
    Statement reviews(db, "SELECT question,payload FROM review LIMIT 0");
    Statement concepts(db, "SELECT first,second FROM concept LIMIT 0");
    if (schema >= 2) {
        Statement order(db, "SELECT completion_order FROM session LIMIT 0");
        Statement index(db, R"(
            SELECT 1 FROM pragma_index_list('session')
            WHERE name='session_completion_order' AND "unique"=1
              AND (SELECT count(*) FROM pragma_index_info('session_completion_order'))=1
              AND EXISTS(SELECT 1 FROM pragma_index_info('session_completion_order') WHERE name='completion_order')
        )");
        if (!index.row()) throw Failure(HASU_STORAGE, "missing unique completion sequence");
    }
    if (schema >= 3) {
        Statement index(db, "SELECT revision,exam,section,topic,type,prompt FROM question LIMIT 0");
        Statement archive(db, "SELECT question,revision,payload FROM archive LIMIT 0");
        Statement key(db, R"(SELECT 1 FROM pragma_foreign_key_list('archive')
                            WHERE "table"='question' AND "from"='question' AND "to"='id')");
        if (!key.row()) throw Failure(HASU_STORAGE,"missing archive reference");
    }
    if (schema >= 4) {
        Statement visibility(db, "SELECT deleted FROM question LIMIT 0");
        Statement sets(db, "SELECT id,rows FROM study_set LIMIT 0");
    }
}

void check_data(sqlite3 *db, int64_t schema) {
    Statement fk(db, "PRAGMA foreign_key_check");
    if (fk.row()) throw Failure(HASU_STORAGE, "broken workspace references");
    // Use the same parser as normal reads. SQLite json_valid alone accepts
    // duplicate keys and can stop at a NUL inside a stored text value.
    auto objects = [&](const char *sql, int columns) {
        Statement read(db, sql);
        while (read.row()) {
            for (int i = 0; i < columns; ++i)
                if (!read.json(i).is_object()) throw Failure(HASU_STORAGE, "expected stored JSON object");
        }
    };
    objects("SELECT payload,projection,context FROM question", 3);
    objects("SELECT payload FROM profile", 1);
    objects("SELECT payload FROM review", 1);
    if (schema >= 3) objects("SELECT payload FROM archive", 1);
    if (schema >= 4) {
        Statement sets(db, "SELECT rows FROM study_set");
        while (sets.row())
            if (!sets.json(0).is_array()) throw Failure(HASU_STORAGE, "invalid study membership");
    }
    Statement sessions(db, schema == 1 ?
        "SELECT snapshot,result,responses,result IS NOT NULL,responses IS NOT NULL,1 FROM session" :
        "SELECT snapshot,result,responses,result IS NOT NULL,responses IS NOT NULL,"
        "(result IS NULL AND completion_order IS NULL) OR (result IS NOT NULL AND "
        "typeof(completion_order)='integer' AND completion_order>0) FROM session");
    while (sessions.row()) {
        auto snapshot = sessions.json(0);
        check_snapshot(snapshot);
        if (sessions.integer(3) != sessions.integer(4) || !sessions.integer(5))
            throw Failure(HASU_STORAGE, "inconsistent session completion");
        if (sessions.integer(3))
            check_lengths(sessions.json(1), sessions.json(2), snapshot.at("rows"));
    }
}

int64_t inspect_schema(sqlite3 *db) {
    Statement id(db, "PRAGMA application_id"), version(db, "PRAGMA user_version");
    id.row();
    version.row();
    auto schema = version.integer(0);
    if (id.integer(0) != 1212240725 || schema < 1 || schema > 4)
        throw Failure(HASU_CONFLICT, "unknown workspace format or schema version");
    check_layout(db, schema);
    return schema;
}

void connect(hasu_workspace &handle, const char *path, int flags) {
    auto code = sqlite3_open_v2(path, &handle.db, flags | SQLITE_OPEN_FULLMUTEX, nullptr);
    if (!handle.db) throw std::bad_alloc();
    check(handle.db, code);
    check(handle.db, sqlite3_busy_timeout(handle.db, 5000));
    exec(handle.db, "PRAGMA foreign_keys=ON");
    Statement enforcement(handle.db, "PRAGMA foreign_keys");
    if (!enforcement.row() || enforcement.integer(0) != 1)
        throw Failure(HASU_STORAGE, "SQLite foreign key enforcement unavailable");
}

static int64_t scalar(sqlite3 *db, const char *sql) {
    Statement query(db, sql);
    if (!query.row()) throw Failure(HASU_STORAGE, "missing SQLite metadata");
    return query.integer(0);
}

static Json counts(sqlite3 *db, int64_t schema) {
    Json result = Json::object();
    for (std::string name : {"question","session","review","profile","concept","archive","study_set"}) {
        if ((schema < 3 && name == "archive") || (schema < 4 && name == "study_set")) continue;
        result[name] = scalar(db, ("SELECT count(*) FROM " + name).c_str());
    }
    // Development schema 3 also stored derived evidence tables.
    for (std::string name : {"evidence","calibration"}) {
        if (scalar(db, ("SELECT count(*) FROM sqlite_schema WHERE type='table' AND name='"+name+"'").c_str()))
            result[name] = scalar(db, ("SELECT count(*) FROM " + name).c_str());
    }
    return result;
}

static void verify(sqlite3 *db, int64_t schema) {
    if (scalar(db, "SELECT count(*) FROM pragma_integrity_check WHERE integrity_check!='ok'"))
        throw Failure(HASU_STORAGE, "SQLite integrity check failed");
    check_data(db, schema);
}

// Poll during index builds and integrity scans as well as between steps.
struct Poll {
    sqlite3 *db;
    Progress progress;
    static int tick(void *ctx) {
        auto &p = static_cast<Poll *>(ctx)->progress;
        return p.callback(p.context, 0, 0) != 0;
    }
    Poll(sqlite3 *db, Progress p) : db(db), progress(p) {
        if (p.callback) sqlite3_progress_handler(db, 5000, tick, this);
    }
    ~Poll() { if (progress.callback) sqlite3_progress_handler(db, 0, nullptr, nullptr); }
};

static const char *reason(int code) {
    switch (code) {
    case SQLITE_BUSY: case SQLITE_LOCKED: return "WorkspaceBusy";
    case SQLITE_FULL: return "InsufficientStorage";
    case SQLITE_NOTADB: case SQLITE_CORRUPT: return "CorruptedWorkspace";
    case SQLITE_ERROR: case SQLITE_SCHEMA: return "InvalidWorkspace";
    case SQLITE_READONLY: case SQLITE_PERM: return "ReadOnly";
    case SQLITE_INTERRUPT: return "Cancelled";
    default: return "Unknown";
    }
}

// The standard SQLite VFS tracks rollback writers by RESERVED locks.
// WAL uses shared-memory slot zero (WAL_WRITE_LOCK in SQLite 3.46.1).
static bool writer(sqlite3 *db) {
    sqlite3_file *file = nullptr;
    check(db, sqlite3_file_control(db, "main", SQLITE_FCNTL_FILE_POINTER, &file));
    int reserved = 0;
    auto io = file->pMethods;
    check(db, io->xCheckReservedLock(file, &reserved));
    if (reserved) return true;
    if (scalar(db, "SELECT journal_mode='wal' FROM pragma_journal_mode")) {
        if (io->iVersion < 2 || !io->xShmLock) throw Failure(HASU_STORAGE,"unsupported WAL probe");
        int rc = io->xShmLock(file, 0, 1, SQLITE_SHM_LOCK | SQLITE_SHM_SHARED);
        if (rc == SQLITE_BUSY) return true;
        check(db, rc);
        check(db, io->xShmLock(file, 0, 1, SQLITE_SHM_UNLOCK | SQLITE_SHM_SHARED));
    }
    return false;
}

static Json preflight(const std::string &path, const Json &request, const Progress &progress) {
    Json result = {{"schema",nullptr},{"targetSchema",4},{"canOpen",false},{"requiresMigration",false},
                   {"backup","none"},{"reversible",false},{"newWorkspace",false}};
    auto finish = [&](const char *status) {
        result["status"] = status;
        return result;
    };
    fs::path file(std::u8string(path.begin(),path.end()));
    std::error_code ec;
    auto state = fs::symlink_status(file, ec);
    if (state.type() == fs::file_type::not_found) {
        auto parent = file.has_parent_path() ? file.parent_path() : fs::path(".");
        if (!fs::is_directory(parent,ec)) return finish("InvalidWorkspace");
        for (auto suffix : {"-wal","-journal","-shm"}) {
            auto sidecar = file;
            sidecar += suffix;
            if (fs::symlink_status(sidecar,ec).type() != fs::file_type::not_found)
                return finish("InvalidWorkspace");
        }
        result["newWorkspace"] = true;
        return finish("NewWorkspace");
    }
    if (ec) return finish("Unknown");
    if (!fs::is_regular_file(file,ec)) return finish("InvalidWorkspace");
    if (fs::file_size(file,ec) < 100) return finish("CorruptedWorkspace");
    if (ec) return finish("Unknown");
    try {
        hasu_workspace source;
        connect(source,path.c_str(),SQLITE_OPEN_READONLY);
        auto db = source.db;
        check(db,sqlite3_busy_timeout(db,0));
        Transaction read(db,false);
        auto id = scalar(db,"PRAGMA application_id");
        auto schema = scalar(db,"PRAGMA user_version");
        result["schema"] = schema;
        if (id != 1212240725) return finish("InvalidWorkspace");
        if (request.contains("previous")) {
            auto &previous = request.at("previous");
            auto low = nonnegative_integer(previous.at("minReadable"));
            auto high = nonnegative_integer(previous.at("maxReadable"));
            require(low > 0 && low <= high,"invalid previous schema range");
            result["previousCanRead"] = low <= schema && schema <= high;
            result["rollbackRequiresRestore"] = low > 4 || high < 4;
        }
        if (schema > 4) return finish("NewerSchemaUnsupported");
        if (schema < 1) return finish("OlderSchemaUnsupported");
        check_layout(db,schema);
        if (writer(db)) return finish("WorkspaceBusy");
        if (request.value("deep",false)) {
            Poll poll(db,progress);
            progress.report(0,0);
            try {
                verify(db,schema);
            } catch (const SqlFailure &) {
                throw;
            } catch (const Failure &e) {
                result["detail"] = e.what();
                return finish("CorruptedWorkspace");
            }
            result["verified"] = true;
        }
        if (request.contains("requiredFlags")) {
            require(request.at("requiredFlags").is_array(),"expected flags array");
            if (!request.at("requiredFlags").empty()) return finish("UnsupportedFeature");
        }
        if (schema < 4 && scalar(db,"SELECT count(*) FROM sqlite_schema WHERE type='trigger'"))
            return finish("UnsupportedFeature");
        result["requiresMigration"] = schema < 4;
        result["backup"] = schema < 4 ? "mandatory" : "recommended";
        if (request.contains("requiredBytes")) {
            require(request.at("requiredBytes").is_number_unsigned(),"expected unsigned requiredBytes");
            auto space = fs::space(file,ec);
            if (ec) return finish("Unknown");
            if (space.available < request.at("requiredBytes").get<uint64_t>())
                return finish("InsufficientStorage");
        }
        sqlite3_vfs *vfs = nullptr;
        check(db,sqlite3_file_control(db,"main",SQLITE_FCNTL_VFS_POINTER,&vfs));
        int writable = 0;
        check(db,vfs->xAccess(vfs,sqlite3_db_filename(db,"main"),SQLITE_ACCESS_READWRITE,&writable));
        if (!writable) return finish("ReadOnly");
        result["canOpen"] = schema == 4;
        return finish(schema < 4 ? "MigrationRequired" : "Compatible");
    } catch (const SqlFailure &e) {
        if (e.code == SQLITE_INTERRUPT && progress.callback) throw;
        result["sqliteCode"] = e.code;
        return finish(reason(e.code));
    } catch (const Failure &e) {
        if (e.status != HASU_STORAGE) throw;
        result["detail"] = e.what();
        return finish("InvalidWorkspace");
    }
}


static Json run(std::string_view op, const Json &request, const Progress &progress, Json &report) {
    auto path = request.at("path").get<std::string>();
    require(!path.empty() && path.find('\0') == path.npos && path != ":memory:" &&
            !path.starts_with("file:"), "expected a workspace filesystem path");
    if (op == "workspace.preflight") return preflight(path,request,progress);
    if (op == "workspace.backup" && request.contains("diagnostics"))
        require(request.at("diagnostics").is_boolean(),"expected boolean diagnostics");
    hasu_workspace source;
    if (op == "workspace.migrate") {
        connect(source,path.c_str(),SQLITE_OPEN_READWRITE);
        if (sqlite3_db_readonly(source.db,"main")) throw SqlFailure(SQLITE_READONLY,"read-only workspace");
        initialize(source.db,&report,progress);
        return report;
    }
    connect(source, path.c_str(), SQLITE_OPEN_READONLY);
    Transaction snapshot(source.db, false);
    auto schema = inspect_schema(source.db);
    Json result = {{"schema", schema}, {"requiresMigration", schema < 4}};
    if (op == "workspace.inspect") return result;
    if (op == "workspace.verifyBackup" || op == "workspace.restore") {
        progress.report(0,0);
        Poll poll(source.db,progress);
        verify(source.db,schema);
        result["verified"] = true;
        result["records"] = counts(source.db,schema);
        fs::path file(std::u8string(path.begin(),path.end()));
        auto manifest = file.parent_path() / "manifest.json";
        std::error_code error;
        auto size = fs::file_size(manifest,error);
        if (error || size > 4096 || file.filename() != "workspace.sqlite")
            throw Failure(HASU_STORAGE,"missing or incomplete backup manifest");
        std::ifstream input(manifest,std::ios::binary);
        std::string bytes(size,' ');
        if (!input.read(bytes.data(),size)) throw Failure(HASU_STORAGE,"cannot read backup manifest");
        auto metadata = stored_json(bytes.data(),static_cast<int>(size));
        auto length = fs::file_size(file,error);
        if (error || !metadata.is_object() || metadata["format"] != "hasu.workspace.v1" ||
            !metadata["schema"].is_number_unsigned() || metadata["schema"] != schema ||
            !metadata["bytes"].is_number_unsigned() || metadata["bytes"] != length ||
            metadata["records"] != result["records"] || !metadata["createdMs"].is_number_unsigned() ||
            !metadata["kernel"].is_string() || metadata["kernel"] == "")
            throw Failure(HASU_STORAGE,"inconsistent backup manifest");
        result["metadata"] = std::move(metadata);
        if (op == "workspace.verifyBackup") return result;
    }

    namespace fs = std::filesystem;
    auto directory = request.at("directory").get<std::string>();
    require(!directory.empty() && directory.find('\0') == directory.npos &&
            !directory.starts_with("file:"), "expected a new backup directory");
    fs::path root(std::u8string(directory.begin(), directory.end()));
    std::error_code ec;
    progress.report(0, 0);
    if (!fs::create_directory(root, ec)) {
        if (ec == std::errc::no_space_on_device) throw SqlFailure(SQLITE_FULL,"destination full");
        throw Failure(ec ? HASU_STORAGE : HASU_CONFLICT, "backup requires a new directory");
    }
    auto temporary = root / "incomplete.sqlite";
    auto final = root / "workspace.sqlite";
    auto manifest = root / "manifest.json";
    bool wroteManifest = false;
    try {
        hasu_workspace target;
        auto filename = temporary.u8string();
        connect(target, reinterpret_cast<const char *>(filename.c_str()),
                SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOFOLLOW);
        using Copy = std::unique_ptr<sqlite3_backup, decltype(&sqlite3_backup_finish)>;
        Copy copy(sqlite3_backup_init(target.db, "main", source.db, "main"), sqlite3_backup_finish);
        if (!copy) throw Failure(HASU_STORAGE, "cannot initialize backup");
        for (;;) {
            int status = sqlite3_backup_step(copy.get(), 128);
            if (status != SQLITE_DONE) check(target.db, status);
            int total = sqlite3_backup_pagecount(copy.get());
            progress.report(total - sqlite3_backup_remaining(copy.get()), total);
            if (status == SQLITE_DONE) break;
        }
        check(target.db, sqlite3_backup_finish(copy.release()));
        if (inspect_schema(target.db) != schema) throw Failure(HASU_STORAGE, "backup schema mismatch");
        exec(target.db,"PRAGMA journal_mode=DELETE");
        Poll poll(target.db,progress);
        verify(target.db,schema);
        if (op == "workspace.backup") {
            auto now = std::chrono::system_clock::now().time_since_epoch();
            auto size = fs::file_size(temporary,ec);
            if (ec) throw Failure(HASU_STORAGE,"cannot measure backup");
            Json metadata = {{"format","hasu.workspace.v1"},{"schema",schema},{"bytes",size},
                             {"kernel",hasu_version()},{"records",counts(target.db,schema)},
                             {"createdMs",std::chrono::duration_cast<std::chrono::milliseconds>(now).count()}};
            auto bytes = metadata.dump();
#if defined(_WIN32)
            auto out = _wfopen(manifest.c_str(),L"wbx");
#else
            auto out = std::fopen(manifest.c_str(),"wbx");
#endif
            if (!out) {
                if (errno == ENOSPC) throw SqlFailure(SQLITE_FULL,"destination full");
                throw Failure(HASU_STORAGE,"cannot create backup manifest");
            }
            wroteManifest = true;
            auto written = std::fwrite(bytes.data(),1,bytes.size(),out);
            if (std::fclose(out) || written != bytes.size()) {
                if (errno == ENOSPC) throw SqlFailure(SQLITE_FULL,"destination full");
                throw Failure(HASU_STORAGE,"cannot write backup manifest");
            }
        }
    } catch (...) {
        if (wroteManifest) fs::remove(manifest,ec);
        fs::remove(temporary, ec);
        fs::remove(root, ec);
        throw;
    }
    // A competing creator may have occupied the final name while we
    // copied pages. Never replace an existing directory entry.
#if defined(__linux__) && defined(RENAME_NOREPLACE)
    if (::renameat2(AT_FDCWD, temporary.c_str(), AT_FDCWD, final.c_str(), RENAME_NOREPLACE))
        ec = std::error_code(errno, std::generic_category());
#else
    fs::create_hard_link(temporary, final, ec);
    if (!ec) {
        std::error_code cleanup;
        fs::remove(temporary, cleanup);
    }
#endif
    if (ec) {
        std::error_code cleanup;
        fs::remove(temporary, cleanup);
        if (wroteManifest) fs::remove(manifest,cleanup);
        fs::remove(root, cleanup);
        throw Failure(ec == std::errc::file_exists ? HASU_CONFLICT : HASU_STORAGE, "cannot publish backup");
    }
    return result;
}

void initialize(sqlite3 *db, Json *report, const Progress &progress) {
    Transaction transaction(db, true);
    Statement id(db, "PRAGMA application_id");
    Statement version(db, "PRAGMA user_version");
    id.row();
    version.row();
    const auto appId = id.integer(0);
    const auto schema = version.integer(0);
    if (report) {
        (*report)["sourceSchema"] = schema;
        if (appId != 1212240725 || schema < 1 || schema > 4)
            throw Failure(HASU_CONFLICT,"unsupported migration source");
        progress.report(0,4);
    }
    Poll poll(db,progress);
    if (appId == 1212240725 && schema == 4) {
        if (report) {
            verify(db,4);
            (*report)["preserved"] = counts(db,4);
            (*report)["verified"] = true;
            progress.report(4,4);
        }
        check_layout(db, 4);
        transaction.commit();
        return;
    }
    if (appId == 0 && schema == 0) {
        Statement objects(db, "SELECT count(*) FROM sqlite_schema");
        objects.row();
        if (objects.integer(0) != 0)
            throw Failure(HASU_CONFLICT, "unknown workspace format");
        exec(db, "CREATE TABLE question (id INTEGER PRIMARY KEY, payload TEXT NOT NULL, projection TEXT NOT NULL, context TEXT NOT NULL);"
                 "CREATE TABLE profile (id TEXT PRIMARY KEY NOT NULL, payload TEXT NOT NULL);"
                 "CREATE TABLE session (id INTEGER PRIMARY KEY, snapshot TEXT NOT NULL, result TEXT, responses TEXT);"
                 "CREATE TABLE review (question INTEGER PRIMARY KEY REFERENCES question(id), payload TEXT NOT NULL);"
                 "CREATE TABLE concept (first INTEGER REFERENCES question(id), second INTEGER REFERENCES question(id),"
                 "PRIMARY KEY(first, second), CHECK(first < second));"
                 "PRAGMA application_id=1212240725;");
    } else if (appId != 1212240725 || (schema < 1 || schema > 3)) {
        throw Failure(HASU_CONFLICT, "unknown workspace format or schema version");
    }
    Json before;
    if (schema) {
        check_layout(db, schema);
        if (scalar(db,"SELECT count(*) FROM sqlite_schema WHERE type='trigger'"))
            throw Failure(HASU_CONFLICT,"unsupported triggers during migration");
        verify(db,schema);
        before = counts(db,schema);
        progress.report(1,4);
    }
    if (schema < 2)
        exec(db, "ALTER TABLE session ADD COLUMN completion_order INTEGER;"
             "UPDATE session SET completion_order=id WHERE result IS NOT NULL;"
             "CREATE UNIQUE INDEX session_completion_order ON session(completion_order) WHERE completion_order IS NOT NULL;"
             "CREATE INDEX session_chronology ON session(json_extract(result,'$.completedAt'),completion_order)"
             " WHERE result IS NOT NULL;"
             "PRAGMA user_version=2;");
    if (report && schema < 2) (*report)["steps"].push_back(2);
    progress.report(2,4);
    if (schema < 3) {
        exec(db, "ALTER TABLE question ADD COLUMN revision INTEGER NOT NULL DEFAULT 1;"
                 "CREATE TABLE archive(question INTEGER REFERENCES question(id), revision INTEGER NOT NULL,"
                 "payload TEXT NOT NULL, PRIMARY KEY(question,revision)) WITHOUT ROWID;");
        for (std::string field : {"exam", "section", "topic", "type", "prompt"}) {
            auto sql = "ALTER TABLE question ADD COLUMN " + field +
                " TEXT GENERATED ALWAYS AS (json_extract(projection,'$." + field + "')) VIRTUAL;"
                "CREATE INDEX question_" + field + " ON question(" + field +
                (field == "prompt" ? " COLLATE NOCASE" : "") + ")";
            exec(db, sql.c_str());
        }
    }
    if (report && schema < 3) (*report)["steps"].push_back(3);
    progress.report(3,4);
    exec(db, "ALTER TABLE question ADD COLUMN deleted INTEGER NOT NULL DEFAULT 0;"
             "CREATE INDEX active_questions ON question(id) WHERE deleted=0;"
             "CREATE TABLE study_set(id TEXT PRIMARY KEY NOT NULL, rows TEXT NOT NULL);"
             "CREATE INDEX review_due ON review(json_extract(payload,'$.due'),question);"
             "PRAGMA user_version=4;");
    check_layout(db, 4);
    if (schema) {
        verify(db,4);
        if (counts(db,schema) != before) throw Failure(HASU_STORAGE,"record count changed");
        if (report) {
            (*report)["steps"].push_back(4);
            (*report)["preserved"] = before;
            (*report)["verified"] = true;
        }
        progress.report(4,4);
    }
    transaction.commit();
}

Json maintenance(std::string_view op, const Json &request, const Progress &progress) {
    Json report = {{"sourceSchema",nullptr},{"targetSchema",4},{"steps",Json::array()},
                   {"verified",false},{"recovery","none"}};
    try {
        return run(op,request,progress,report);
    } catch (const Failure &failure) {
        if (failure.status == HASU_INVALID) throw;
        auto sql = dynamic_cast<const SqlFailure *>(&failure);
        if (op == "workspace.inspect" || (op == "workspace.backup" && !request.value("diagnostics",false))) {
            if (sql && sql->code == SQLITE_INTERRUPT && progress.callback)
                throw Failure(HASU_CANCELLED,"operation cancelled");
            throw;
        }
        auto status = failure.status;
        if (sql && sql->code == SQLITE_INTERRUPT && progress.callback) status = HASU_CANCELLED;
        report["status"] = status == HASU_CANCELLED ? "Cancelled" : sql ? reason(sql->code) :
                           status == HASU_CONFLICT ? "Conflict" : "VerificationFailed";
        report["reason"] = failure.what();
        if (sql) report["sqliteCode"] = sql->code;
        report["verified"] = false;
        report["steps"] = Json::array();
        report["recovery"] = "retain source and backup, repeat preflight before retry";
        throw Failure(status,report.dump().c_str());
    }
}
}
