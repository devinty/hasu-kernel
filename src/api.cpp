#include "engine.hpp"
#include <sqlite3.h>
#include <unicode/unistr.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <filesystem>
#include <set>
#include <random>
#include <string_view>

struct hasu_workspace {
    uint64_t instance = 0;
    sqlite3 *db = nullptr;
    ~hasu_workspace() { sqlite3_close(db); }
};

namespace {
using namespace hasu;

void check(sqlite3 *db, int code) {
    if (code != SQLITE_OK)
        throw Failure(HASU_STORAGE, sqlite3_errmsg(db));
}

void exec(sqlite3 *db, const char *sql) {
    check(db, sqlite3_exec(db, sql, nullptr, nullptr, nullptr));
}

Json stored_json(const char *data, int length) {
    if (!data || std::memchr(data, 0, length))
        throw Failure(HASU_STORAGE, "missing or truncated workspace JSON");
    try {
        // Stored snapshots can wrap a request in additional containers.
        return parse_json({data, static_cast<size_t>(length)}, true, 272);
    } catch (const Json::exception &) {
        throw Failure(HASU_STORAGE, "malformed workspace JSON");
    } catch (const Failure &failure) {
        throw Failure(HASU_STORAGE, failure.what());
    }
}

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

void check_layout(sqlite3 *db, int64_t schema) {
    Statement constraints(db, R"(
        SELECT EXISTS(SELECT 1 FROM pragma_table_info('question') WHERE name='id' AND pk=1)
           AND EXISTS(SELECT 1 FROM pragma_table_info('session') WHERE name='id' AND pk=1)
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
    }
    if (schema >= 4) {
        Statement visibility(db, "SELECT deleted FROM question LIMIT 0");
        Statement sets(db, "SELECT id,rows FROM study_set LIMIT 0");
    }
}

void check_snapshot(const Json &snapshot);
void check_lengths(const Json &result, const Json &responses, const Json &rows);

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

Json protect(const Json &request, bool backup, const Progress &progress) {
    auto path = request.at("path").get<std::string>();
    require(!path.empty() && path.find('\0') == path.npos && path != ":memory:" &&
            !path.starts_with("file:"), "expected a workspace filesystem path");
    hasu_workspace source;
    connect(source, path.c_str(), SQLITE_OPEN_READONLY);
    Transaction snapshot(source.db, false);
    auto schema = inspect_schema(source.db);
    Json result = {{"schema", schema}, {"requiresMigration", schema < 4}};
    if (!backup) return result;

    namespace fs = std::filesystem;
    auto directory = request.at("directory").get<std::string>();
    require(!directory.empty() && directory.find('\0') == directory.npos &&
            !directory.starts_with("file:"), "expected a new backup directory");
    fs::path root(std::u8string(directory.begin(), directory.end()));
    std::error_code ec;
    progress.report(0, 0);
    if (!fs::create_directory(root, ec))
        throw Failure(ec ? HASU_STORAGE : HASU_CONFLICT, "backup requires a new directory");
    auto temporary = root / "incomplete.sqlite";
    auto final = root / "workspace.sqlite";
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
        Statement integrity(target.db, "SELECT 1 FROM pragma_quick_check WHERE quick_check!='ok'");
        if (integrity.row()) throw Failure(HASU_STORAGE, "backup integrity check failed");
        check_data(target.db, schema);
    } catch (...) {
        fs::remove(temporary, ec);
        fs::remove(root, ec);
        throw;
    }
    fs::rename(temporary, final, ec);
    if (ec) throw Failure(HASU_STORAGE, "cannot publish backup");
    return result;
}

void initialize(sqlite3 *db) {
    Transaction transaction(db, true);
    Statement id(db, "PRAGMA application_id");
    Statement version(db, "PRAGMA user_version");
    id.row();
    version.row();
    const auto appId = id.integer(0);
    const auto schema = version.integer(0);
    if (appId == 1212240725 && schema == 4) {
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
    if (schema) {
        check_layout(db, schema);
        check_data(db, schema);
    }
    if (schema < 2)
        exec(db, "ALTER TABLE session ADD COLUMN completion_order INTEGER;"
             "UPDATE session SET completion_order=id WHERE result IS NOT NULL;"
             "CREATE UNIQUE INDEX session_completion_order ON session(completion_order) WHERE completion_order IS NOT NULL;"
             "CREATE INDEX session_chronology ON session(json_extract(result,'$.completedAt'),completion_order)"
             " WHERE result IS NOT NULL;"
             "PRAGMA user_version=2;");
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
    exec(db, "ALTER TABLE question ADD COLUMN deleted INTEGER NOT NULL DEFAULT 0;"
             "CREATE INDEX active_questions ON question(id) WHERE deleted=0;"
             "CREATE TABLE study_set(id TEXT PRIMARY KEY NOT NULL, rows TEXT NOT NULL);"
             "CREATE INDEX review_due ON review(json_extract(payload,'$.due'),question);"
             "PRAGMA user_version=4;");
    check_layout(db, 4);
    transaction.commit();
}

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

template<class Accept>
Json read_bank(sqlite3 *db, const Progress &progress, bool projected, Accept accept) {
    Json rows = Json::array();
    scan_bank(db, progress, projected, [&](int64_t id, Json item) {
        if (accept(item)) rows.push_back({{"row", id}, {"question", std::move(item)}});
        return false;
    });
    return rows;
}

void validate_question(const Json &question) {
    require(question.is_object() && question.contains("prompt") && question.at("prompt").is_string()
            && question.at("prompt") != "", "expected a question with nonempty prompt");
    auto type = kind(question);
    require(type == "choice" || type == "truefalse" || type == "fill" || type == "numerical" ||
            type == "descriptive", "unsupported question type");
    for (const auto *field : {"exam", "section", "topic"}) {
        require(!question.contains(field) || question.at(field).is_string(), "classification must be a string");
    }
    auto options = choices(question);
    require(options.is_array() && std::all_of(options.begin(), options.end(), [](const Json &value) {
        return value.is_string();
    }), "choices must be an array of strings");
    if (question.contains("tolerance")) {
        auto tolerance = question.at("tolerance").get<double>();
        require(std::isfinite(tolerance) && tolerance >= 0, "invalid tolerance");
    }
}

struct Inspection {
    std::string format = "unknown";
    Json findings = Json::array();
    std::vector<size_t> path;
    size_t total = 0, errors = 0, retained = 0;
    std::set<std::string> ids, delivered;

    void add(const char *code, Json index, const char *field, bool fatal = false) {
        ++total;
        errors += fatal;
        if (findings.size() < 100)
            findings.push_back({{"code",code},{"index",index},{"path",path},{"field",field},
                                {"severity",fatal ? "error" : "warning"}});
    }

    void check(size_t index, const Json &source, const Json &item, const SourceWarnings &warnings) {
        auto remember = [&](auto &keys, std::string value, const char *code, const char *field) {
            if (keys.contains(value)) add(code,index,field);
            else if (value.size() + 64 <= 16777216 - retained) {
                retained += value.size() + 64;
                keys.insert(std::move(value));
            } else add("comparisonLimit",index,field);
        };
        if (source.contains("id") && !source.at("id").is_null())
            remember(ids,source.at("id").dump(),"duplicateId","id");
        remember(delivered,item.dump(),"duplicateProjection","projection");
        for (auto field : {"exam","section","topic"})
            if (item.at(field) == "") add("missingClassification",index,field);
        std::set<std::string> labels;
        for (const auto &label : item.at("choices"))
            if (!labels.insert(label.get<std::string>()).second) {
                add("duplicateLabel",index,"choices");
                break;
            }
        if (warnings.aliases > 1) add("multipleAnswerFields",index,"correct");
        if (warnings.duplicateOptionId) add("duplicateOptionId",index,"choices");
        if (warnings.ambiguousAnswer) add("ambiguousAnswer",index,"correct");
        if (warnings.invalidMarking) add("invalidMarking",index,"marking");
        if (warnings.badTolerance) add("unparsedTolerance",index,"tolerance");
        else if (!eligible(item) && !warnings.ambiguousAnswer)
            add(!warnings.aliases ? "unresolvedKey" : kind(item) == "numerical" ? "invalidNumber" :
                "invalidAnswer", index,"correct");
    }

    Json result(Json counts) const {
        counts["format"] = format;
        counts["diagnostics"] = findings;
        counts["diagnosticCount"] = total;
        counts["errors"] = errors;
        counts["truncated"] = total > findings.size();
        return counts;
    }
};

Json import_questions(sqlite3 *db, const Json &input, const Progress &progress, bool preview, Inspection *inspection = nullptr) {
    // Borrow records from the parsed request and share their parent context.
    using Context = std::shared_ptr<const Json>;
    struct Row { const Json *original; Context context; };
    std::vector<Row> rows;
    std::vector<std::vector<size_t>> locations;
    size_t inheritedBytes = 0;
    auto collect = [&](auto &&visit, const Json &node, const Context &context, int depth) -> void {
        require(depth < 128, "question collection nesting is too deep");
        auto record = [&](const Json *value) {
            if (inspection) {
                require(rows.size() < 200000, "inspection limit");
                locations.push_back(inspection->path);
            }
            rows.push_back({value, context});
            if (rows.size() % 256 == 0) progress.report(0, 0);
        };
        auto child = [&](const Json &value, const Context &parent, size_t position) {
            if (inspection) inspection->path.push_back(position);
            visit(visit, value, parent, depth+1);
            if (inspection) inspection->path.pop_back();
        };
        if (!node.is_array() && !node.is_object()) {
            require(inspection, "question collection contains a non-object");
            inspection->add("invalidRecord",rows.size(),"record",true);
            record(nullptr);
            return;
        }
        if (node.is_array()) {
            for (size_t i=0;i<node.size();++i) child(node[i],context,i);
            return;
        }
        try {
            if (!source_prompt(node).empty()) {
                record(&node);
                return;
            }
        } catch (const Failure &failure) {
            if (!inspection || std::string_view(failure.what()) != "missing question prompt") throw;
            inspection->add("missingPrompt",rows.size(),"prompt",true);
            record(nullptr);
            return;
        }
        auto fields = project_context(node);
        if (inspection) {
            for (auto name : {"exam","section","topic","scenario","domain","module"}) {
                if (node.contains(name) && node.at(name).is_structured() &&
                    (node.at(name).is_array() || fields.at(std::string_view(name)=="domain" ? "section" :
                     std::string_view(name)=="module" ? "topic" : name) == ""))
                    inspection->add("invalidContext",nullptr,name);
            }
        }
        for (const auto &[field, value] : context->items())
            if (fields.at(field) == "") fields[field] = value;
        if (inspection) {
            inheritedBytes += fields.dump().size();
            require(inheritedBytes <= 67108864, "inspection limit");
        }
        Context inherited = std::make_shared<Json>(std::move(fields));
        bool collection = false;
        const bool explicitChildren = node.contains("questions");
        size_t position = 0;
        for (auto it=node.begin();it!=node.end();++it,++position) {
            if (explicitChildren ? it.key()=="questions" : it->is_structured()) {
                child(*it,inherited,position);
                collection = true;
            }
        }
        if (!collection) {
            require(inspection, "expected a question or collection");
            inspection->add("missingPrompt",rows.size(),"prompt",true);
            record(nullptr);
        }
    };
    progress.report(0, 0);
    collect(collect, input, std::make_shared<Json>(Json::object()), 0);
    require(!rows.empty(), "expected a nonempty question bank");
    Statement insert(db, "INSERT INTO question(payload,projection,context) VALUES(?,?,?)");
    progress.report(0, rows.size());
    size_t done = 0, available = 0;
    Json unresolved = Json::array();
    for (const auto &row : rows) {
        if (inspection) {
            inspection->path = locations.at(done);
            if (!row.original) {
                progress.report(++done, rows.size());
                continue;
            }
        }
        SourceWarnings warnings;
        auto projection = project_question(*row.original, inspection ? &warnings : nullptr);
        auto inherited = Json::object();
        for (const auto &[field, value] : row.context->items()) {
            if (projection.at(field) == "" && value != "") {
                projection[field] = value;
                inherited[field] = value;
            }
        }
        if (inspection) {
            try {
                validate_question(projection);
            } catch (const Failure &failure) {
                if (failure.status != HASU_INVALID) throw;
                bool tolerance = std::string_view(failure.what()) == "invalid tolerance";
                inspection->add(tolerance ? "invalidTolerance" : "unsupportedType",done,
                                tolerance ? "tolerance" : "type",true);
                progress.report(++done,rows.size());
                continue;
            }
            inspection->check(done,*row.original,projection,warnings);
        } else validate_question(projection);
        // Serialization also validates UTF-8 from CSV cells during preflight.
        auto payload = row.original->dump();
        if (preview) {
            if (eligible(projection)) ++available;
            else if (unresolved.size() < 100) unresolved.push_back(done);
        } else {
            insert.bind(1, payload);
            insert.bind(2, projection.dump());
            insert.bind(3, inherited.dump());
            insert.row();
            insert.reset();
        }
        progress.report(++done, rows.size());
    }
    if (preview)
        return {{"total", done}, {"eligible", available}, {"unresolved", done - available},
                {"unresolvedIndices", unresolved}};
    return {{"added", done}};
}

Json inspect_import(sqlite3 *db, const char *input, const Progress &progress) {
    Inspection inspection;
    progress.report(0,0);
    try {
        // Bound separator-heavy documents before building the DOM. Count
        // even quoted delimiters conservatively across all three formats.
        size_t separators = 0, bytes = 0;
        for (const char *p=input; *p && bytes <= 67108864 && separators <= 2000000; ++p) {
            separators += *p==',' || *p=='[' || *p=='{' || *p=='\n' || *p==':';
            if (++bytes % 65536 == 0) progress.report(0,0);
        }
        if (bytes > 67108864 || separators > 2000000)
            inspection.add("inputLimit",nullptr,"document",true);
        else {
            auto parsed = parse_import(input, progress, &inspection.format);
            auto counts = import_questions(db, parsed, progress, true, &inspection);
            return inspection.result(std::move(counts));
        }
    } catch (const Failure &failure) {
        if (failure.status != HASU_INVALID) throw;
        inspection.add(std::string_view(failure.what()) == "inspection limit" ? "inputLimit" : "invalidDocument",nullptr,"document",true);
    } catch (const Json::exception &) {
        inspection.add("invalidDocument",nullptr,"document",true);
    }
    return inspection.result({{"total",nullptr},{"eligible",nullptr},{"unresolved",nullptr}});
}

using Output = std::unique_ptr<char, decltype(&std::free)>;

Output export_questions(sqlite3 *db, const Progress &progress) {
    Statement count(db, "SELECT count(*) FROM question WHERE deleted=0");
    count.row();
    auto total = count.integer(0);
    Statement read(db, "SELECT payload,context FROM question WHERE deleted=0 ORDER BY id");
    // Build in the malloc-owned ABI buffer. Keep ownership until commit,
    // including on a failed growth, serialization error or cancellation.
    Output output(nullptr, &std::free);
    size_t capacity = 0, used = 0;
    auto append = [&](std::string_view text) {
        if (text.size() > SIZE_MAX - used - 1) throw std::bad_alloc();
        size_t needed = used + text.size() + 1;
        if (needed > capacity) {
            capacity = std::max(needed, capacity > SIZE_MAX / 2 ? needed : capacity * 2);
            auto *old = output.release();
            auto *grown = static_cast<char *>(std::realloc(old, capacity));
            if (!grown) {
                std::free(old);
                throw std::bad_alloc();
            }
            output.reset(grown);
        }
        std::memcpy(output.get() + used, text.data(), text.size());
        used += text.size();
    };
    append(R"({"questions":[)");
    uint64_t done = 0;
    progress.report(0, total);
    while (read.row()) {
        auto original = read.json(0);
        auto context = read.json(1);
        if (done) append(",");
        if (context.empty()) {
            append(original.dump());
        } else {
            context["questions"] = Json::array();
            context["questions"].push_back(std::move(original));
            append(context.dump());
        }
        progress.report(++done, total);
    }
    append("]}");
    output.get()[used] = 0;
    return output;
}

bool matches(const Json &question, const Json &filter, const char *field) {
    return !filter.contains(field) || question.value(field, std::string()) == filter.at(field).get<std::string>();
}

Json public_question(const Json &question) {
    Json result = {{"prompt", question.at("prompt")}, {"type", kind(question)}, {"choices", choices(question)},
                   {"multiple", key(question).size() > 1 && !choices(question).empty()}};
    for (const char *field : {"scenario", "exam", "section", "topic"}) {
        if (question.contains(field))
            result[field] = question.at(field);
    }
    return result;
}

Json group_counts(const Json &groups, const std::string &mode, int total) {
    Json allocation = {{"groups", groups}, {"total", total}, {"mode", mode}};
    if (mode == "weighted") {
        allocation["weights"] = Json::array();
        for (const auto &group : groups)
            allocation["weights"].push_back(group.at("weight"));
    }
    return quotas(allocation);
}

Json portable_settings(const Json &profile) {
    require(profile.at("format") == "fancy.ai-exam-profile" && profile.at("schemaVersion") == 1,
            "unsupported portable profile format");
    require(!profile.contains("archived") || profile.at("archived").is_boolean(), "invalid archive flag");
    int count = bounded_integer(profile.at("count"), 1, 10000);
    Json settings = {{"count", count}, {"groups", Json::array()}, {"mode", "manual"},
                     {"types", profile.at("types")}, {"marking", profile.at("marking")}};
    require(settings.at("marking").is_object(), "invalid profile marking");
    require(settings.at("types").is_array() && !settings.at("types").empty(), "profile needs response types");
    auto exam = profile.value("bankExam", std::string());
    if (!exam.empty())
        settings["exam"] = exam;
    settings["marking"]["profileScoring"] = true;
    settings["marking"]["domains"] = Json::object();
    const auto &domains = profile.at("domains");
    require(domains.is_array() && !domains.empty(), "expected profile domains");
    auto counts = group_counts(domains, profile.at("domainMode").get<std::string>(), count);
    std::set<std::string> domainLabels;
    for (size_t i = 0; i < domains.size(); ++i) {
        const auto &domain = domains[i];
        auto name = domain.value("bankLabel", std::string());
        if (name.empty())
            name = domain.at("name").get<std::string>();
        auto allocation = counts[i].get<int>();
        require(!name.empty() && domainLabels.insert(name).second, "empty or duplicate domain name");
        if (domain.contains("marking") && !domain.at("marking").is_null())
            settings["marking"]["domains"][name] = domain.at("marking");
        auto mode = domain.value("moduleMode", std::string("off"));
        if (mode == "off") {
            settings["groups"].push_back({{"section", name}, {"quota", allocation}});
        } else {
            const auto &modules = domain.at("modules");
            require(modules.is_array() && !modules.empty(), "expected profile modules");
            auto moduleCounts = group_counts(modules, mode, allocation);
            std::set<std::string> moduleLabels;
            for (size_t j = 0; j < modules.size(); ++j) {
                auto topic = modules[j].value("bankLabel", std::string());
                if (topic.empty())
                    topic = modules[j].at("name").get<std::string>();
                require(!topic.empty() && moduleLabels.insert(topic).second, "empty or duplicate module name");
                settings["groups"].push_back({{"section", name}, {"topic", topic}, {"quota", moduleCounts[j]}});
            }
        }
    }
    return settings;
}

void validate_marking(const Json &rule, bool domainsAllowed) {
    require(rule.is_object(), "marking must be an object");
    for (const auto *field : {"correct", "wrong", "blank", "selectionPenalty"}) {
        if (!rule.contains(field))
            continue;
        const auto &value = rule.at(field);
        require(value.is_number() && std::isfinite(value.get<double>()) && value >= 0,
                "marking values must be finite and nonnegative");
    }
    for (const auto *field : {"partial", "profileScoring"})
        require(!rule.contains(field) || rule.at(field).is_boolean(), "invalid marking flag");
    if (rule.contains("domains")) {
        const auto &domains = rule.at("domains");
        require(domainsAllowed && domains.is_object(), "invalid domain marking rules");
        for (const auto &domain : domains)
            validate_marking(domain, false);
    }
}

void validate_settings(const Json &settings) {
    require(settings.is_object(), "exam settings must be an object");
    const auto count = bounded_integer(settings.value("count", Json(1)), 1, 10000);
    for (const auto *field : {"exam", "section", "topic"})
        require(!settings.contains(field) || settings.at(field).is_string(), "invalid exam filter");
    require(!settings.contains("adaptive") || settings.at("adaptive").is_boolean(), "invalid adaptive flag");
    const auto types = settings.value("types", Json::array());
    require(types.is_array(), "types must be an array");
    for (const auto &type : types)
        require(type == "choice" || type == "truefalse" || type == "numerical" ||
                type == "fill" || type == "descriptive", "unknown response type");
    validate_marking(settings.value("marking", Json::object()), true);
    if (!settings.contains("groups")) {
        require(!settings.contains("mode"), "allocation mode requires groups");
        return;
    }
    const auto &groups = settings.at("groups");
    require(groups.is_array() && !groups.empty(), "expected allocation groups");
    for (const auto &group : groups) {
        require(group.is_object(), "invalid allocation group");
        for (const auto *field : {"section", "topic"})
            require(!group.contains(field) || group.at(field).is_string(), "invalid group filter");
    }
    auto counts = group_counts(groups, settings.value("mode", std::string("equal")), count);
    int sum = 0;
    for (const auto &value : counts)
        sum += value.get<int>();
    require(sum == count, "blueprint did not allocate all questions");
}

void check_snapshot(const Json &snapshot) {
    if (!snapshot.contains("items") || !snapshot.at("items").is_array() || snapshot.at("items").empty() ||
        !snapshot.contains("rows") || !snapshot.at("rows").is_array() ||
        snapshot.at("rows").size() != snapshot.at("items").size() ||
        !snapshot.contains("marking") || !snapshot.at("marking").is_object())
        throw Failure(HASU_STORAGE, "invalid session snapshot");
    try {
        std::set<int64_t> ids;
        for (const auto &row : snapshot.at("rows")) {
            auto id = nonnegative_integer(row);
            require(id && ids.insert(id).second, "invalid snapshot row");
        }
        for (const auto &item : snapshot.at("items")) validate_question(item);
        validate_marking(snapshot.at("marking"), true);
    } catch (const Failure &) {
        throw Failure(HASU_STORAGE, "invalid session snapshot data");
    } catch (const Json::exception &) {
        throw Failure(HASU_STORAGE, "invalid session snapshot type");
    }
}

void check_lengths(const Json &result, const Json &responses, const Json &rows) {
    if (!result.contains("states") || !result.at("states").is_array() ||
        result.at("states").size() != rows.size() || !responses.is_array() || responses.size() != rows.size())
        throw Failure(HASU_STORAGE, "inconsistent attempt lengths");
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto &state = result.at("states").at(i);
        if (!responses.at(i).is_object() ||
            (state != "correct" && state != "wrong" && state != "blank" && state != "pending"))
            throw Failure(HASU_STORAGE, "invalid attempt state or response");
    }
}

template<class Visit>
void each_attempt(sqlite3 *db, const Progress &progress, Visit visit, bool sequence = false) {
    Statement count(db, "SELECT count(*) FROM session WHERE result IS NOT NULL");
    count.row();
    auto total = count.integer(0);
    progress.report(0, total);
    uint64_t done = 0;
    Statement read(db, sequence ?
                       "SELECT id,result,responses,snapshot FROM session WHERE result IS NOT NULL ORDER BY completion_order" :
                       "SELECT id,result,responses,snapshot FROM session WHERE result IS NOT NULL "
                       "ORDER BY json_extract(result,'$.completedAt'),completion_order");
    while (read.row()) {
        auto snapshot = read.json(3);
        check_snapshot(snapshot);
        auto result = read.json(1);
        auto responses = read.json(2);
        const auto &rows = snapshot.at("rows");
        check_lengths(result, responses, rows);
        try {
            nonnegative_integer(result.at("completedAt"));
            visit(Json{{"session", read.integer(0)}, {"result", result}, {"responses", responses}, {"rows", rows}}, snapshot.at("items"));
        } catch (const Json::exception &) {
            throw Failure(HASU_STORAGE, "invalid attempt data");
        } catch (const Failure &failure) {
            throw Failure(HASU_STORAGE, failure.what());
        }
        progress.report(++done, total);
    }
}

Json save_session(sqlite3 *db, const Json &selected, const Json &ids, const Json &marking,
                  const Json &savedSettings, const Json &view) {
    Statement save(db, "INSERT INTO session(snapshot) VALUES(?)");
    save.bind(1, Json{{"items", selected}, {"rows", ids}, {"marking", marking},
                      {"settings", savedSettings}}.dump());
    save.row();
    return {{"session", sqlite3_last_insert_rowid(db)}, {"questions", view}};
}

// Shuffle row identifiers so a small draw doesn't retain every question.
// Use a specified permutation instead of implementation-defined std::shuffle.
template<class Visit>
void draw_rows(sqlite3 *db, const Json &options, const Progress &progress, Visit visit) {
    auto seed = nonnegative_integer(options.at("seed"));
    std::set<int64_t> seen;
    if (options.value("excludeSeen", false)) {
        each_attempt(db, progress, [&](const Json &attempt, const Json &) {
            for (const auto &row : attempt.at("rows")) seen.insert(nonnegative_integer(row));
        });
    }
    Statement read(db, "SELECT id FROM question WHERE deleted=0 ORDER BY id");
    std::vector<int64_t> ids;
    uint64_t scanned = 0;
    progress.report(0, 0);
    while (read.row()) {
        auto id = read.integer(0);
        if (!seen.contains(id)) ids.push_back(id);
        if (++scanned % 1024 == 0) progress.report(scanned, 0);
    }
    std::mt19937_64 random(static_cast<uint64_t>(seed));
    Statement item(db, "SELECT projection FROM question WHERE id=?");
    const auto total = ids.size();
    while (!ids.empty()) {
        const uint64_t n = ids.size();
        const uint64_t threshold = (uint64_t{0} - n) % n;
        auto value = random();
        while (value < threshold) value = random();
        auto &slot = ids[value % n];
        auto id = slot;
        slot = ids.back();
        ids.pop_back();
        item.bind(1, id);
        if (!item.row()) throw Failure(HASU_STORAGE, "missing draw candidate");
        auto question = item.json(0);
        if (!question.is_object()) throw Failure(HASU_STORAGE, "invalid draw candidate");
        bool stop = visit(id, std::move(question));
        item.reset();
        progress.report(total - ids.size(), total);
        if (stop) break;
    }
}

Json start(sqlite3 *db, const Json &request, const Progress &progress, bool preview,
           const Json *draw = nullptr, bool optimal = false) {
    Json settings = request;
    if (request.contains("profile")) {
        Statement read(db, "SELECT payload FROM profile WHERE id=?");
        read.bind(1, request.at("profile").get<std::string>());
        if (!read.row())
            throw Failure(HASU_NOT_FOUND, "profile not found");
        settings = read.json(0);
    }
    auto savedSettings = settings;
    if (settings.contains("format")) {
        require(!settings.value("archived", false), "profile is archived");
        settings = portable_settings(settings);
    }
    validate_settings(settings);
    int count = settings.value("count", 1);
    auto types = settings.value("types", Json::array());
    require(types.is_array(), "types must be an array");
    auto accept = [&](const Json &item) {
        bool allowed = types.empty() || std::find(types.begin(), types.end(), kind(item)) != types.end();
        if (!allowed && kind(item) == "truefalse")
            allowed = std::find(types.begin(), types.end(), "choice") != types.end();
        return allowed && matches(item, settings, "exam") && matches(item, settings, "section") &&
               matches(item, settings, "topic") && eligible(item);
    };
    const bool adaptive = settings.value("adaptive", false);
    auto groups = settings.value("groups", Json::array({Json::object()}));
    auto counts = group_counts(groups, settings.value("mode", std::string("equal")), count);
    if (optimal) {
        require(!adaptive && groups.size() <= 128, "invalid maximum matching settings");
        std::vector<std::vector<int64_t>> pools(groups.size());
        size_t edges = 0, overlap = 0, candidates = 0;
        auto collect = [&](int64_t id, Json item) {
            if (!accept(item)) return false;
            size_t before = edges;
            for (size_t g=0; g<groups.size(); ++g) {
                const auto &filter = groups.at(g);
                if (matches(item,filter,"section") && matches(item,filter,"topic")) {
                    require(++edges <= 1000000, "matching edge limit");
                    pools[g].push_back(id);
                }
            }
            if (edges > before) require(++candidates <= 200000, "matching candidate limit");
            if (edges > before+1) ++overlap;
            return false;
        };
        if (draw) draw_rows(db,*draw,progress,collect);
        else scan_bank(db,progress,true,collect);
        auto assignment = match_groups(counts,pools,progress);
        Json summary = Json::array(), selected = Json::array(), ids = Json::array(), view = Json::array();
        int filled = 0;
        for (size_t g=0; g<groups.size(); ++g) {
            filled += static_cast<int>(assignment[g].size());
            summary.push_back({{"requested",counts.at(g)},{"filled",assignment[g].size()},
                               {"pool",pools[g].size()}});
        }
        if (preview) return {{"requested",count},{"maximum",filled},{"shortfall",count-filled},
                             {"available",filled == count},{"overlap",overlap},{"groups",summary}};
        if (filled != count) throw Failure(HASU_CONFLICT,"infeasible quotas");
        Statement read(db,"SELECT projection FROM question WHERE id=?");
        for (const auto &group : assignment) {
            for (auto id : group) {
                read.bind(1,id);
                if (!read.row()) throw Failure(HASU_STORAGE,"missing assigned question");
                auto item = read.json(0);
                view.push_back(public_question(item));
                ids.push_back(id);
                selected.push_back(std::move(item));
                read.reset();
                progress.report(ids.size(),count);
            }
        }
        savedSettings = {{"policy","maximum-v1"},{"settings",savedSettings}};
        if (draw) {
            savedSettings["seed"] = draw->at("seed");
            savedSettings["excludeSeen"] = draw->value("excludeSeen",false);
        }
        return save_session(db,selected,ids,settings.value("marking",Json::object()),savedSettings,view);
    }
    struct Candidate { int64_t id; Json item; };
    struct Group {
        int requested, filled;
        std::vector<Candidate> members;
    };
    std::vector<Group> allocation;
    std::set<size_t> pending;
    for (size_t i = 0; i < groups.size(); ++i) {
        auto requested = counts.at(i).get<int>();
        allocation.push_back({requested, 0, {}});
        if (requested) pending.insert(i);
    }
    // Each group receives the earliest matching rows left by prior groups.
    // Visiting rows in order and assigning each to the first open matching
    // group gives that same greedy result without holding the whole pool.
    auto place = [&](int64_t id, Json item) {
        for (auto slot = pending.begin(); slot != pending.end(); ++slot) {
            const auto &filter = groups.at(*slot);
            if (!matches(item, filter, "section") || !matches(item, filter, "topic")) continue;
            auto &group = allocation[*slot];
            if (!preview) group.members.push_back({id, std::move(item)});
            if (++group.filled == group.requested) pending.erase(slot);
            break;
        }
        return pending.empty();
    };
    std::vector<Candidate> ranked;
    auto consider = [&](int64_t id, Json item) {
        if (!accept(item)) return false;
        if (!adaptive) return place(id, std::move(item));
        ranked.push_back({id, std::move(item)});
        return false;
    };
    if (draw) {
        draw_rows(db, *draw, progress, consider);
        savedSettings = {{"settings", savedSettings}, {"seed", draw->at("seed")},
                         {"excludeSeen", draw->value("excludeSeen", false)}};
    } else {
        scan_bank(db, progress, true, consider);
    }
    if (adaptive) {
        std::map<int64_t, int> priority;
        each_attempt(db, {}, [&](const Json &attempt, const Json &) {
            const auto &states = attempt.at("result").at("states");
            for (size_t i = 0; i < states.size(); ++i) {
                if (states[i] == "correct" || states[i] == "wrong")
                    priority[attempt.at("rows").at(i).get<int64_t>()] = states[i] == "wrong" ? 2 : 0;
            }
        });
        auto rank = [&](const Candidate &row) {
            auto found = priority.find(row.id);
            return found == priority.end() ? 1 : found->second;
        };
        std::stable_sort(ranked.begin(), ranked.end(), [&](const auto &a, const auto &b) { return rank(a) > rank(b); });
        for (auto &row : ranked)
            if (place(row.id, std::move(row.item))) break;
    }
    if (preview) {
        Json summary = Json::array();
        for (const auto &group : allocation)
            summary.push_back({{"requested", group.requested}, {"filled", group.filled}});
        return {{"available", pending.empty()}, {"groups", std::move(summary)}};
    }
    if (!pending.empty()) throw Failure(HASU_CONFLICT, "insufficient eligible questions for requested allocation");
    Json selected = Json::array(), ids = Json::array(), view = Json::array();
    for (auto &group : allocation) {
        for (auto &row : group.members) {
            view.push_back(public_question(row.item));
            ids.push_back(row.id);
            selected.push_back(std::move(row.item));
        }
    }
    return save_session(db, selected, ids, settings.value("marking", Json::object()), savedSettings, view);
}

Json open_exams(sqlite3 *db, const Json &request, const Progress &progress) {
    auto limit = bounded_integer(request.value("limit", Json(100)), 1, 1000);
    Statement read(db, "SELECT id FROM session WHERE result IS NULL AND id>? ORDER BY id LIMIT ?");
    read.bind(1, nonnegative_integer(request.value("after", Json(0))));
    read.bind(2, limit + 1);
    Json ids = Json::array(), next = nullptr;
    while (read.row()) {
        if (ids.size() == static_cast<size_t>(limit)) {
            next = ids.back();
            break;
        }
        ids.push_back(read.integer(0));
        progress.report(ids.size(), 0);
    }
    return {{"sessions", ids}, {"next", next}};
}

Json checkpoint(sqlite3 *db, int64_t id, Json &snapshot, const Json &request, const Progress &progress) {
    const auto &items = snapshot.at("items");
    const auto &responses = request.at("responses");
    require(responses.is_array() && responses.size() == items.size(), "one response per question is required");
    auto position = bounded_integer(request.at("position"), 0, static_cast<int>(items.size()) - 1);
    auto elapsed = nonnegative_integer(request.at("elapsedMs"));
    auto revision = nonnegative_integer(request.at("revision"));
    require(revision < INT64_MAX, "checkpoint revision exhausted");
    if (snapshot.contains("draft"))
        require(elapsed >= snapshot.at("draft").at("elapsedMs"), "elapsed time cannot decrease");
    for (size_t i = 0; i < items.size(); ++i) {
        const auto &response = responses.at(i);
        auto selected = validate_response(items.at(i), response);
        require(!response.contains("grade"), "cannot grade a draft");
        if (response.value("skipped", false))
            require(selected.empty() && !response.value("checked", false), "skipped response must be blank");
        progress.report(i + 1, items.size());
    }
    snapshot["draft"] = {{"revision", revision + 1}, {"responses", responses},
                         {"position", position}, {"elapsedMs", elapsed}};
    Statement save(db, "UPDATE session SET snapshot=? WHERE id=? AND result IS NULL");
    save.bind(1, snapshot.dump());
    save.bind(2, id);
    save.row();
    return {{"session", id}, {"revision", revision + 1}};
}

Json session(sqlite3 *db, const Json &request, std::string_view op, const Progress &progress) {
    auto id = nonnegative_integer(request.at("session"));
    Statement read(db, "SELECT snapshot,result IS NOT NULL,result,responses FROM session WHERE id=?");
    read.bind(1, id);
    if (!read.row())
        throw Failure(HASU_NOT_FOUND, "session not found");
    if (op == "exam.review") {
        if (!read.integer(1)) throw Failure(HASU_CONFLICT, "session still open");
        auto snapshot = read.json(0);
        check_snapshot(snapshot);
        auto result = read.json(2), responses = read.json(3);
        check_lengths(result, responses, snapshot.at("rows"));
        return {{"session", id}, {"rows", snapshot.at("rows")}, {"questions", snapshot.at("items")},
                {"responses", responses}, {"result", result}};
    }
    if (op == "exam.result") {
        if (!read.integer(1))
            return {{"session", id}, {"completed", false}};
        return {{"session", id}, {"completed", true}, {"result", read.json(2)}};
    }
    if (read.integer(1))
        throw Failure(HASU_CONFLICT, "session already completed");
    auto snapshot = read.json(0);
    check_snapshot(snapshot);
    const auto &items = snapshot.at("items");
    auto revision = snapshot.contains("draft") ? nonnegative_integer(snapshot.at("draft").at("revision")) : 0;
    if (op == "exam.resume") {
        Json view = Json::array();
        for (const auto &item : items) {
            view.push_back(public_question(item));
            progress.report(view.size(), items.size());
        }
        return {{"session", id}, {"questions", view}, {"revision", revision},
                {"draft", snapshot.value("draft", Json(nullptr))}};
    }
    if (op == "exam.checkpoint" || op == "exam.finish") {
        if (nonnegative_integer(request.at("revision")) != revision)
            throw Failure(HASU_CONFLICT, "stale checkpoint");
        if (op == "exam.checkpoint") return checkpoint(db, id, snapshot, request, progress);
        require(!request.contains("responses"), "finish uses the saved responses");
        if (!revision) throw Failure(HASU_CONFLICT, "no saved checkpoint");
    }
    const auto &responses = op == "exam.finish" ? snapshot.at("draft").at("responses") : request.at("responses");
    auto result = score(snapshot.at("items"), responses, snapshot.at("marking"));
    auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    result["completedAt"] = now;
    Statement sequence(db, "SELECT coalesce(max(completion_order),0) FROM session WHERE completion_order IS NOT NULL");
    sequence.row();
    auto previous = sequence.integer(0);
    if (previous < 0 || previous == INT64_MAX) throw Failure(HASU_STORAGE, "invalid completion sequence");
    Statement save(db, "UPDATE session SET result=?,responses=?,completion_order=? WHERE id=?");
    save.bind(1, result.dump());
    save.bind(2, responses.dump());
    save.bind(3, previous + 1);
    save.bind(4, id);
    save.row();
    return result;
}

Json history(sqlite3 *db, const Progress &progress) {
    Json output = Json::array();
    each_attempt(db, progress, [&](Json attempt, const Json &) { output.push_back(std::move(attempt)); });
    return output;
}

Json analytics(sqlite3 *db, const Progress &progress) {
    Json calibration = Json::object();
    std::map<int64_t, int64_t> streak;
    std::map<int64_t, int64_t> lastGraded;
    int64_t correct = 0, graded = 0, mastered = 0, retained = 0, spaced = 0;
    each_attempt(db, progress, [&](const Json &attempt, const Json &) {
        const auto &states = attempt.at("result").at("states");
        for (size_t i = 0; i < states.size(); ++i) {
            auto state = states[i].get<std::string>();
            if (state != "correct" && state != "wrong")
                continue;
            ++graded;
            correct += state == "correct";
            auto row = attempt.at("rows")[i].get<int64_t>();
            auto timestamp = attempt.at("result").at("completedAt").get<int64_t>();
            auto previous = lastGraded.find(row);
            if (previous != lastGraded.end() && timestamp - previous->second >= 86400000) {
                ++spaced;
                retained += state == "correct";
            }
            lastGraded[row] = timestamp;
            auto confidence = attempt.at("responses")[i].value("confidence", std::string());
            if (!confidence.empty()) {
                auto &bin = calibration[confidence];
                if (bin.is_null())
                    bin = Json::object();
                bin["graded"] = bin.value("graded", int64_t{0}) + 1;
                bin["correct"] = bin.value("correct", int64_t{0}) + (state == "correct");
            }
            if (state == "wrong")
                streak[row] = 0;
            else if (confidence != "Guessing")
                ++streak[row];
        }
    });
    for (const auto &[row, count] : streak)
        mastered += count >= 2;
    return {{"graded", graded}, {"correct", correct}, {"attemptedRows", lastGraded.size()},
            {"twoSuccessStreakRows", mastered}, {"confidence", calibration},
            {"retention", {{"graded", spaced}, {"correct", retained}}}};
}

struct EvidenceGroup {
    struct Outcome { int64_t grades = 0; bool first = false, latest = false; };
    std::map<int64_t,Outcome> seen;
    int64_t sessions = 0, lastSession = 0, correct = 0, wrong = 0, blank = 0, pending = 0;
    int64_t active = 0, available = 0, due = 0, covered = 0;

    void observe(int64_t session, int64_t id, const Json &state) {
        if (lastSession != session) {
            lastSession = session;
            ++sessions;
        }
        auto &row = seen[id];
        if (state == "blank") ++blank;
        else if (state == "pending") ++pending;
        else {
            row.latest = state == "correct";
            if (row.grades++ == 0) row.first = row.latest;
            if (row.latest) ++correct;
            else ++wrong;
        }
    }

    Json report() const {
        int64_t graded = 0, first = 0, latest = 0, improved = 0, declined = 0;
        for (const auto &[id,row] : seen) {
            if (!row.grades) continue;
            ++graded;
            first += row.first;
            latest += row.latest;
            improved += !row.first && row.latest;
            declined += row.first && !row.latest;
        }
        auto ratio = [](int64_t n, int64_t d) -> Json {
            return d ? Json(static_cast<double>(n)/static_cast<double>(d)) : Json(nullptr);
        };
        return {{"sessions",sessions},{"presentations",correct+wrong+blank+pending},
                {"correct",correct},{"wrong",wrong},{"blank",blank},{"pending",pending},
                {"graded",correct+wrong},{"uniquePresented",seen.size()},{"uniqueGraded",graded},
                {"firstCorrect",first},{"latestCorrect",latest},{"improved",improved},{"declined",declined},
                {"repeatGrades",correct+wrong-graded},{"accuracy",ratio(correct,correct+wrong)},
                {"firstAccuracy",ratio(first,graded)},{"latestAccuracy",ratio(latest,graded)},
                {"current",{{"active",active},{"eligible",available},{"due",due},{"graded",covered}}}};
    }
};

Json hierarchy(sqlite3 *db, const Json &request, const Progress &progress) {
    auto from = nonnegative_integer(request.value("from",Json(0)));
    auto until = nonnegative_integer(request.value("until",Json(INT64_MAX)));
    auto now = nonnegative_integer(request.at("now"));
    require(from < until && now <= 253402300799999LL,"invalid evidence times");
    auto by = request.value("by",std::string("topic"));
    require(by=="exam" || by=="section" || by=="topic" || by=="type","invalid dimension");
    std::map<std::vector<std::string>,EvidenceGroup> groups;
    EvidenceGroup total;
    auto group = [&](const Json &item) -> EvidenceGroup & {
        std::vector<std::string> path;
        if (by == "type") path.push_back(kind(item));
        else for (auto name : {"exam","section","topic"}) {
            path.push_back(item.value(name,std::string()));
            if (by == name) break;
        }
        return groups[path];
    };
    each_attempt(db,progress,[&](const Json &attempt,const Json &items) {
        const auto &result = attempt.at("result");
        auto time = nonnegative_integer(result.at("completedAt"));
        if (time < from || time >= until) return;
        auto session = nonnegative_integer(attempt.at("session"));
        for (size_t i=0;i<items.size();++i) {
            auto id = nonnegative_integer(attempt.at("rows").at(i));
            const auto &state = result.at("states").at(i);
            total.observe(session,id,state);
            group(items.at(i)).observe(session,id,state);
        }
    },true);
    Statement read(db,"SELECT q.id,q.projection,coalesce(r.payload,'null') FROM question q "
                      "LEFT JOIN review r ON r.question=q.id WHERE q.deleted=0 ORDER BY q.id");
    while (read.row()) {
        auto item = read.json(1), schedule = read.json(2);
        bool usable = eligible(item);
        if (!schedule.is_null() && (!schedule.contains("due") || !schedule.at("due").is_number_integer() ||
                schedule.at("due") < 0 || (schedule.at("due").is_number_unsigned() &&
                schedule.at("due").get<uint64_t>() > INT64_MAX)))
            throw Failure(HASU_STORAGE,"invalid review schedule");
        bool due = !schedule.is_null() && schedule.at("due").get<int64_t>() <= now;
        for (auto *bucket : {&total,&group(item)}) {
            ++bucket->active;
            bucket->available += usable;
            bucket->due += due;
            auto it = bucket->seen.find(read.integer(0));
            bucket->covered += it != bucket->seen.end() && it->second.grades;
        }
        if (total.active % 256 == 0) progress.report(total.active,0);
    }
    Json output = Json::array();
    for (const auto &[path,bucket] : groups) {
        output.push_back({{"path",path},{"evidence",bucket.report()}});
        if (output.size() % 256 == 0) progress.report(output.size(),0);
    }
    return {{"by",by},{"total",total.report()},{"groups",std::move(output)}};
}

Json evidence(sqlite3 *db, const Json &request, const Progress &progress) {
    auto from = nonnegative_integer(request.value("from", Json(0)));
    auto until = nonnegative_integer(request.value("until", Json(INT64_MAX)));
    require(from < until, "invalid time range");
    struct Row {
        int64_t graded = 0;
        bool first = false, latest = false;
    };
    std::map<int64_t, Row> seen;
    int64_t sessions = 0, correct = 0, wrong = 0, blank = 0, pending = 0;
    each_attempt(db, progress, [&](const Json &attempt, const Json &) {
        const auto &result = attempt.at("result");
        auto time = nonnegative_integer(result.at("completedAt"));
        if (time < from || time >= until) return;
        ++sessions;
        const auto &states = result.at("states");
        for (size_t i = 0; i < states.size(); ++i) {
            auto &row = seen[nonnegative_integer(attempt.at("rows").at(i))];
            const auto &state = states.at(i);
            if (state == "blank") { ++blank; continue; }
            if (state == "pending") { ++pending; continue; }
            if (state != "correct" && state != "wrong")
                throw Failure(HASU_STORAGE, "unknown result state");
            row.latest = state == "correct";
            if (row.graded++ == 0) row.first = row.latest;
            if (row.latest) ++correct;
            else ++wrong;
        }
    }, true);
    int64_t unique = 0, first = 0, latest = 0;
    for (const auto &[id, row] : seen) {
        if (!row.graded) continue;
        ++unique;
        first += row.first;
        latest += row.latest;
    }
    // Only read active identifiers. Deleted rows remain in historical counts.
    Statement read(db, "SELECT id FROM question WHERE deleted=0 ORDER BY id");
    int64_t active = 0, presented = 0, answered = 0;
    while (read.row()) {
        ++active;
        auto found = seen.find(read.integer(0));
        if (found != seen.end()) {
            ++presented;
            answered += found->second.graded != 0;
        }
        if (active % 1024 == 0) progress.report(active, 0);
    }
    return {{"sessions", sessions}, {"correct", correct}, {"wrong", wrong}, {"blank", blank},
            {"pending", pending}, {"graded", correct + wrong}, {"uniqueGraded", unique},
            {"firstCorrect", first}, {"latestCorrect", latest}, {"repeatGrades", correct + wrong - unique},
            {"coverage", {{"active", active}, {"presented", presented}, {"graded", answered}}}};
}

Json workload(sqlite3 *db, const Json &request, const Progress &progress) {
    auto now = nonnegative_integer(request.at("now"));
    require(now <= 253402300799999LL, "invalid review timestamp");
    Statement read(db, "SELECT r.payload FROM review r JOIN question q ON q.id=r.question WHERE q.deleted=0");
    int64_t count = 0, due = 0, next = INT64_MAX;
    while (read.row()) {
        auto state = read.json(0);
        if (!state.contains("due") || !state.at("due").is_number_integer() || state.at("due") < 0 ||
            state.at("due") > INT64_MAX)
            throw Failure(HASU_STORAGE, "invalid review due date");
        auto time = state.at("due").get<int64_t>();
        if (time <= now) ++due;
        else next = std::min(time, next);
        progress.report(++count, 0);
    }
    return {{"scheduled", count}, {"due", due}, {"nextDue", next == INT64_MAX ? Json(nullptr) : Json(next)}};
}

Json breakdown(sqlite3 *db, const Json &request, const Progress &progress) {
    auto field = request.at("by").get<std::string>();
    require(field == "exam" || field == "section" || field == "topic" || field == "type", "invalid grouping");
    auto from = nonnegative_integer(request.value("from", Json(0)));
    auto until = nonnegative_integer(request.value("until", Json(INT64_MAX)));
    require(from < until, "invalid time range");
    struct Counts { int64_t total = 0, graded = 0, correct = 0; };
    std::map<std::string, Counts> bins;
    each_attempt(db, progress, [&](const Json &attempt, const Json &items) {
        const auto &result = attempt.at("result");
        auto at = nonnegative_integer(result.at("completedAt"));
        if (at < from || at >= until) return;
        for (size_t i = 0; i < items.size(); ++i) {
            auto &bin = bins[items.at(i).value(field, std::string())];
            const auto &state = result.at("states").at(i);
            ++bin.total;
            bin.graded += state == "correct" || state == "wrong";
            bin.correct += state == "correct";
        }
    });
    Json output = Json::array();
    for (const auto &[label, bin] : bins)
        output.push_back({{"label", label}, {"total", bin.total}, {"graded", bin.graded}, {"correct", bin.correct}});
    return output;
}

// A token is valid only on its originating connection. data_version covers
// other connections, total_changes also catches this connection's writes.
std::string generation(hasu_workspace &workspace) {
    Statement version(workspace.db, "PRAGMA data_version");
    version.row();
    return std::to_string(workspace.instance) + "/" + std::to_string(version.integer(0)) +
           "/" + std::to_string(sqlite3_total_changes64(workspace.db));
}

// Use the stored scoring projection and the exact same eligibility policy
// as exam selection. Filtering happens before SQL grouping and pagination.
void eligible_sql(sqlite3_context *context, int, sqlite3_value **args) noexcept {
    try {
        auto text = reinterpret_cast<const char *>(sqlite3_value_text(args[0]));
        auto item = stored_json(text, sqlite3_value_bytes(args[0]));
        sqlite3_result_int(context, eligible(item));
    } catch (const std::bad_alloc &) {
        sqlite3_result_error_nomem(context);
    } catch (...) {
        sqlite3_result_error(context, "invalid stored question projection", -1);
    }
}

void fold_text(sqlite3_context *context, int, sqlite3_value **args) noexcept {
    try {
        auto text = reinterpret_cast<const char *>(sqlite3_value_text(args[0]));
        if (!text) {
            if (sqlite3_value_type(args[0]) == SQLITE_NULL) sqlite3_result_null(context);
            else sqlite3_result_error_nomem(context);
            return;
        }
        auto value = icu::UnicodeString::fromUTF8(icu::StringPiece(text, sqlite3_value_bytes(args[0])));
        std::string result;
        value.foldCase().toUTF8String(result);
        if (value.isBogus()) sqlite3_result_error_nomem(context);
        else sqlite3_result_text64(context, result.data(), result.size(), SQLITE_TRANSIENT, SQLITE_UTF8);
    } catch (...) {
        sqlite3_result_error_nomem(context);
    }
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

Json page(sqlite3 *db, const Json &request, const Progress &progress, bool enhanced, bool facets, bool compact = false) {
    require(request.is_object(), "expected page settings");
    int limit = bounded_integer(request.value("limit", Json(100)), 1, 1000);
    std::string field;
    if (facets) {
        field = request.at("by").get<std::string>();
        require(field == "exam" || field == "section" || field == "topic" || field == "type", "invalid facet");
    }
    std::string sql = facets ? "SELECT json_quote(" + field + "),count(*) FROM question WHERE deleted=?"
                             : "SELECT id,revision,payload,context FROM question WHERE deleted=? AND id>?";
    if (compact) sql = "SELECT id,revision,projection FROM question WHERE deleted=? AND id>?";
    std::vector<std::string> params;
    if (facets && request.contains("after")) {
        sql += " AND " + field + ">?";
        params.push_back(request.at("after").get<std::string>());
    }
    for (auto label : {"exam", "section", "topic", "type"}) {
        if (request.contains(label)) {
            sql += std::string(" AND ") + label + "=?";
            params.push_back(request.at(label).get<std::string>());
        }
    }
    if (enhanced && request.contains("eligible"))
        sql += request.at("eligible").get<bool>() ? " AND hasu_eligible(projection)" : " AND NOT hasu_eligible(projection)";
    if (request.contains("study")) {
        sql += " AND id IN (SELECT value FROM study_set,json_each(study_set.rows) WHERE study_set.id=?)";
        params.push_back(request.at("study").get<std::string>());
    }
    if (request.contains("search")) {
        auto term = request.at("search").get<std::string>();
        require(term.size() <= 4096 && term.find('\0') == term.npos, "invalid search");
        bool contains = request.value("contains", false);
        if (enhanced) {
            auto scope = request.value("scope", std::string("prompt"));
            require(scope == "prompt" || scope == "all", "invalid search scope");
            auto match = [&](std::string column) {
                params.push_back(term);
                return "instr(hasu_fold(" + column + "),hasu_fold(?))" + (contains ? ">0" : "=1");
            };
            sql += " AND (" + match("prompt");
            if (scope == "all") {
                sql += " OR EXISTS(SELECT 1 FROM json_each(question.projection,'$.choices') WHERE " + match("value") + ")";
                sql += " OR (json_type(payload,'$.explanation')='text' AND " + match("json_extract(payload,'$.explanation')") + ")";
            }
            sql += ")";
        } else {
            std::string pattern = contains ? "%" : "";
            for (char c : term) {
                if (c == '%' || c == '_' || c == '!') pattern += '!';
                pattern += c;
            }
            sql += " AND prompt LIKE ? ESCAPE '!'";
            params.push_back(pattern + "%");
        }
    }
    sql += facets ? " GROUP BY " + field + " ORDER BY " + field + " LIMIT ?" : " ORDER BY id LIMIT ?";
    progress.report(0, 0);
    Statement read(db, sql.c_str());
    read.bind(1, request.value("deleted", false));
    int pos = 2;
    if (!facets) read.bind(pos++, nonnegative_integer(request.value("after", Json(0))));
    for (const auto &param : params) read.bind(pos++, param);
    read.bind(pos, limit + 1);
    Json items = Json::array(), next = nullptr;
    while (read.row()) {
        if (items.size() == static_cast<size_t>(limit)) {
            next = items.back().at(facets ? "label" : "row");
            break;
        }
        if (facets)
            items.push_back({{"label", read.json(0)}, {"count", read.integer(1)}});
        else if (compact) {
            auto item = read.json(2);
            const auto &prompt = item.at("prompt").get_ref<const std::string &>();
            size_t end = std::min<size_t>(160, prompt.size());
            while (end && end < prompt.size() && (prompt[end] & 0xc0) == 0x80) --end;
            items.push_back({{"row",read.integer(0)}, {"revision",read.integer(1)},
                             {"preview",prompt.substr(0,end)}, {"promptBytes",prompt.size()},
                             {"truncated",end < prompt.size()}, {"type",kind(item)},
                             {"exam",item.value("exam","")}, {"section",item.value("section","")},
                             {"topic",item.value("topic","")}, {"optionCount",choices(item).size()},
                             {"eligible",eligible(item)}, {"deleted",request.value("deleted",false)}});
        } else
            items.push_back({{"row", read.integer(0)}, {"revision", read.integer(1)},
                             {"question", read.json(2)}, {"context", read.json(3)}});
        progress.report(items.size(), 0);
    }
    return {{"items", std::move(items)}, {"next", next}};
}

Json browse(hasu_workspace &workspace, const Json &request, const Progress &progress, bool facets, bool compact = false) {
    auto token = generation(workspace);
    if (compact) {
        require(request.is_object() && !request.contains("sort"), "expected row order");
        nlohmann::json filters = request;
        for (auto field : {"after","token","limit"}) filters.erase(field);
        token += "/summaries/" + filters.dump() + "/";
        require(request.contains("after") == request.contains("token"), "incomplete cursor");
    }
    if (request.contains("after") || request.contains("token")) {
        if (request.at("token").get<std::string>() != token + (compact ? request.at("after").dump() : ""))
            throw Failure(HASU_CONFLICT, "workspace changed, restart browsing");
    }
    ScanProgress scan(workspace.db, progress);
    try {
        auto result = page(workspace.db, request, progress, true, facets, compact);
        if (compact) token += result.at("next").dump();
        result["token"] = token;
        return result;
    } catch (const Failure &) {
        if (scan.cancelled) throw Failure(HASU_CANCELLED, "scan cancelled");
        throw;
    }
}

Json revisions(sqlite3 *db, const Json &request, std::string_view op, const Progress &progress) {
    auto id = nonnegative_integer(request.at("row"));
    Statement current(db, "SELECT revision,payload,context,deleted FROM question WHERE id=?");
    current.bind(1, id);
    if (!current.row()) throw Failure(HASU_NOT_FOUND, "question not found");
    auto revision = current.integer(0);
    progress.report(0, revision);
    if (op == "question.detail")
        return {{"row",id},{"revision",revision},{"question",current.json(1)},
                {"context",current.json(2)},{"deleted",current.integer(3) != 0}};
    if (op == "question.revisions") {
        Statement read(db, "SELECT revision,payload FROM archive WHERE question=? ORDER BY revision");
        read.bind(1, id);
        Json history = Json::array();
        while (read.row()) {
            history.push_back({{"revision", read.integer(0)}, {"question", read.json(1)}});
            progress.report(history.size(), revision);
        }
        history.push_back({{"revision", revision}, {"question", current.json(1)}});
        progress.report(revision, revision);
        return history;
    }
    if (nonnegative_integer(request.at("revision")) != revision)
        throw Failure(HASU_CONFLICT, "stale question revision");
    if (revision == INT64_MAX) throw Failure(HASU_CONFLICT, "revision exhausted");
    bool deleted = current.integer(3) != 0;
    if (deleted != (op == "question.restore"))
        throw Failure(HASU_CONFLICT, "question visibility changed");
    Statement archive(db, "INSERT INTO archive SELECT id,revision,payload FROM question WHERE id=?");
    archive.bind(1, id);
    archive.row();
    if (op != "question.revise" && op != "question.patch") {
        Statement change(db, "UPDATE question SET revision=revision+1,deleted=? WHERE id=?");
        change.bind(1, !deleted);
        change.bind(2, id);
        change.row();
        progress.report(revision, revision);
        return {{"row", id}, {"revision", revision + 1}};
    }
    auto original = current.json(1);
    Json replacement;
    if (op == "question.patch") {
        const auto &fields = request.at("fields");
        require(fields.is_object() && !fields.empty(), "expected nonempty field updates");
        replacement = original;
        for (const auto &[name, value] : fields.items()) replacement[name] = value;
    } else {
        replacement = request.at("question");
    }
    require(replacement.is_object(), "expected question object");
    for (auto key : {"id", "uid"}) {
        require(original.contains(key) == replacement.contains(key) &&
                (!original.contains(key) || original.at(key).dump() == replacement.at(key).dump()),
                "cannot change source identifier");
    }
    auto projected = project_question(replacement);
    require(!projected.is_null(), "expected nonempty prompt");
    auto context = current.json(2);
    for (auto &[field, value] : context.items()) {
        if (projected.at(field) == "") projected[field] = value;
    }
    validate_question(projected);
    Statement update(db, "UPDATE question SET revision=revision+1,payload=?,projection=? WHERE id=?");
    update.bind(1, replacement.dump());
    update.bind(2, projected.dump());
    update.bind(3, id);
    update.row();
    progress.report(revision, revision);
    return {{"row", id}, {"revision", revision + 1}};
}

// Bulk descriptors are explicit optimistic edits, not persistent batch IDs.
// The caller's transaction encloses every archive and update.
Json bulk(sqlite3 *db, const Json &request, bool preview, bool undo, const Progress &progress) {
    const auto &rows = request.at("rows");
    require(rows.is_array() && !rows.empty() && rows.size() <= 2000, "invalid bulk selection");
    auto action = request.at("action").get<std::string>();
    bool edit = action == (undo ? "previous" : "patch");
    require(edit || action == "delete" || action == "restore", "invalid bulk action");
    require(request.contains("fields") == (edit && !undo), "unexpected or missing fields");
    if (edit && !undo) {
        const auto &fields = request.at("fields");
        require(fields.is_object() && !fields.empty(), "expected fields");
        for (const auto &[name,value] : fields.items()) {
            require(name == "exam" || name == "section" || name == "topic" || name == "tags",
                    "unsupported bulk field");
            if (name == "tags")
                require(value.is_array() && std::all_of(value.begin(),value.end(),
                        [](const Json &tag){ return tag.is_string(); }), "expected tag strings");
            else require(value.is_string(), "expected classification string");
        }
        require(fields.dump().size() <= 4096, "bulk fields too large");
    }
    std::set<int64_t> seen;
    Json items = Json::array(), changed = Json::array();
    Statement read(db,"SELECT revision,deleted,payload,projection FROM question WHERE id=?");
    size_t conflicts = 0, done = 0, bytes = 0;
    progress.report(0, rows.size());
    for (const auto &target : rows) {
        auto id = nonnegative_integer(target.at("row"));
        auto revision = nonnegative_integer(target.at("revision"));
        require(seen.insert(id).second, "duplicate bulk row");
        read.bind(1,id);
        Json detail = {{"row",id},{"revision",revision}};
        const char *reason = nullptr;
        if (!read.row()) reason = "missing";
        else if (read.integer(0) != revision || revision == INT64_MAX) reason = "revision";
        else if (bool(read.integer(1)) != (action == "restore")) reason = "visibility";
        bool noop = false;
        Json change = detail;
        if (!reason && edit) {
            auto original = read.json(2);
            if (undo) {
                Statement archive(db,"SELECT payload FROM archive WHERE question=? AND revision=?");
                archive.bind(1,id);
                archive.bind(2,revision-1);
                if (!archive.row()) throw Failure(HASU_CONFLICT,"missing previous revision");
                change["question"] = archive.json(0);
            } else {
                auto replacement = original;
                for (const auto &[name,value] : request.at("fields").items()) {
                    if (name == "tags" && !original.contains(name)) reason = "missingTags";
                    if (preview) detail["before"][name] = original.contains(name) ? original.at(name) : Json(nullptr);
                    replacement[name] = value;
                }
                auto projected = project_question(replacement);
                for (const auto &[name,value] : request.at("fields").items())
                    if (name != "tags" && (value == "" || projected.at(name) != value)) reason = "classification";
                noop = replacement.dump() == original.dump();
                change["question"] = std::move(replacement);
            }
        }
        if (reason) {
            if (!preview) throw Failure(HASU_CONFLICT,"bulk conflict, preview again");
            detail["conflict"] = reason;
            ++conflicts;
        } else if (!noop) {
            if (!preview)
                revisions(db,change,edit ? "question.revise" :
                          action == "delete" ? "question.delete" : "question.restore",{});
            changed.push_back({{"row",id},{"revision",revision+1}});
        }
        if (preview) {
            detail["noop"] = !reason && noop;
            if (!reason) detail["eligible"] = eligible(read.json(3));
            bytes += detail.dump().size();
            require(bytes <= 8388608,"preview too large");
            items.push_back(std::move(detail));
        }
        read.reset();
        progress.report(++done,rows.size());
    }
    Json result = {{"selected",rows.size()},{"affected",changed.size()}};
    if (preview) {
        result["items"] = std::move(items);
        result["conflicts"] = conflicts;
        if (edit) result["fields"] = request.at("fields");
    } else if (!undo && !changed.empty()) {
        result["undo"] = {{"action",edit ? "previous" : action == "delete" ? "restore" : "delete"},
                          {"rows",std::move(changed)}};
    }
    return result;
}

void check_active(sqlite3 *db, int64_t row) {
    Statement read(db, "SELECT deleted FROM question WHERE id=?");
    read.bind(1, row);
    if (read.row() && read.integer(0))
        throw Failure(HASU_CONFLICT, "question is deleted");
}

template<class Accept>
void visit_rows(sqlite3 *db, const Json &rows, const Progress &progress, Accept accept) {
    Statement read(db, "SELECT deleted,projection FROM question WHERE id=?");
    std::set<int64_t> seen;
    for (const auto &value : rows) {
        auto row = nonnegative_integer(value);
        require(seen.insert(row).second, "duplicate question");
        read.bind(1, row);
        if (!read.row()) throw Failure(HASU_NOT_FOUND, "question not found");
        if (read.integer(0)) throw Failure(HASU_CONFLICT, "question is deleted");
        accept(read);
        read.reset();
        progress.report(seen.size(), rows.size());
    }
}

Json study(sqlite3 *db, std::string_view op, const Json &request, const Progress &progress) {
    if (op == "study.list") {
        Statement read(db, "SELECT json_quote(id),json_array_length(rows) FROM study_set ORDER BY id");
        Json sets = Json::array();
        while (read.row()) {
            sets.push_back({{"id", read.json(0)}, {"count", read.integer(1)}});
            progress.report(sets.size(), 0);
        }
        return sets;
    }
    auto id = request.at("id").get<std::string>();
    require(id.find_first_not_of(" \t\r\n") != std::string::npos, "empty study set id");
    if (op != "study.save") {
        Statement read(db, "SELECT rows FROM study_set WHERE id=?");
        read.bind(1, id);
        if (!read.row()) throw Failure(HASU_NOT_FOUND, "study set not found");
        if (op == "study.get") return {{"id", id}, {"rows", read.json(0)}};
        Statement remove(db, "DELETE FROM study_set WHERE id=?");
        remove.bind(1, id);
        remove.row();
        return {{"id", id}};
    }
    const auto &rows = request.at("rows");
    require(rows.is_array() && rows.size() <= 10000, "expected up to 10000 rows");
    visit_rows(db, rows, progress, [](Statement &) {});
    Statement save(db, "INSERT INTO study_set(id,rows) VALUES(?,?) ON CONFLICT(id) DO UPDATE SET rows=excluded.rows");
    save.bind(1, id);
    save.bind(2, rows.dump());
    save.row();
    return {{"id", id}, {"count", rows.size()}};
}

Json practice(sqlite3 *db, const Json &request, const Progress &progress) {
    const auto &rows = request.at("rows");
    require(rows.is_array() && !rows.empty() && rows.size() <= 10000, "expected 1 to 10000 rows");
    auto marking = request.value("marking", Json::object());
    validate_marking(marking, true);
    Json items = Json::array(), view = Json::array();
    visit_rows(db, rows, progress, [&](Statement &read) {
        auto item = read.json(1);
        if (!eligible(item)) throw Failure(HASU_CONFLICT, "question unavailable for practice");
        view.push_back(public_question(item));
        items.push_back(std::move(item));
    });
    return save_session(db, items, rows, marking, request, view);
}

Json due(sqlite3 *db, const Json &request, const Progress &progress) {
    auto now = nonnegative_integer(request.at("now"));
    require(now <= 253402300799999LL, "invalid review timestamp");
    auto limit = bounded_integer(request.value("limit", Json(100)), 1, 1000);
    Statement read(db, "SELECT r.question,r.payload,q.projection FROM review r JOIN question q ON q.id=r.question "
                       "WHERE q.deleted=0 AND json_extract(r.payload,'$.due')<=? "
                       "ORDER BY json_extract(r.payload,'$.due'),r.question LIMIT ?");
    read.bind(1, now);
    read.bind(2, limit);
    Json queue = Json::array();
    while (read.row()) {
        queue.push_back({{"row", read.integer(0)}, {"schedule", read.json(1)},
                         {"question", public_question(read.json(2))}});
        progress.report(queue.size(), 0);
    }
    return queue;
}

Json attempts(sqlite3 *db, const Json &request, const Progress &progress) {
    auto limit = bounded_integer(request.value("limit", Json(100)), 1, 1000);
    std::string sql = "SELECT id,completion_order,result FROM session WHERE result IS NOT NULL";
    if (request.contains("before")) sql += " AND completion_order<?";
    sql += " ORDER BY completion_order DESC LIMIT ?";
    Statement read(db, sql.c_str());
    int pos = 1;
    if (request.contains("before")) read.bind(pos++, nonnegative_integer(request.at("before")));
    read.bind(pos, limit + 1);
    Json items = Json::array(), next = nullptr;
    while (read.row()) {
        if (items.size() == static_cast<size_t>(limit)) {
            next = items.back().at("order");
            break;
        }
        items.push_back({{"session", read.integer(0)}, {"order", read.integer(1)}, {"result", read.json(2)}});
        progress.report(items.size(), 0);
    }
    return {{"items", std::move(items)}, {"next", next}};
}

Json dispatch(hasu_workspace &workspace, std::string_view op, const Json &request, const Progress &progress) {
    auto db = workspace.db;
    if (op == "kernel.capabilities") {
        require(request.is_object(), "expected discovery object");
        return {{"abi", hasu_abi_version()}, {"release", hasu_version()}, {"schema", 4},
                {"groups", {"kernel","workspace","question","profile","study","blueprint",
                            "exam","attempt","learning","review","concept"}},
                {"features", {{"kernel.capabilities",1},{"question.browse",1},{"exam.draw",1},{"question.summaries",1},{"question.detail",1},{"question.inspectImport",1},
                              {"question.bulkPreview",1},{"question.bulkApply",1},{"question.bulkUndo",1},
                              {"exam.maximum",1},{"exam.maximumPreview",1},{"learning.hierarchy",1}}},
                {"formats", {"json","jsonl","csv"}},
                {"types", {"choice","truefalse","fill","numerical","descriptive"}},
                {"selection", {"greedy","adaptive","seeded","maximum-v1"}},
                {"limits", {{"page",1000},{"searchBytes",4096},{"exam",10000}}},
                {"optional", {{"streamingImport",false}}}};
    }
    if (op == "question.bulkPreview" || op == "question.bulkApply" || op == "question.bulkUndo")
        return bulk(db,request,op == "question.bulkPreview",op == "question.bulkUndo",progress);
    if (op == "question.summaries") return browse(workspace, request, progress, false, true);
    if (op == "question.detail") return revisions(db, request, op, progress);
    if (op == "question.browse" || op == "question.facets")
        return browse(workspace, request, progress, op == "question.facets");
    if (op == "study.read") {
        auto result = study(db, "study.get", request, progress);
        result["token"] = generation(workspace) + "/" + request.at("id").get<std::string>();
        return result;
    }
    if (op == "study.replace" || op == "study.remove") {
        if (request.at("token").get<std::string>() != generation(workspace) + "/" + request.at("id").get<std::string>())
            throw Failure(HASU_CONFLICT, "workspace changed, reload study set");
        study(db, "study.get", request, progress);
        return study(db, op == "study.replace" ? "study.save" : "study.delete", request, progress);
    }
    if (op == "study.create") {
        Statement exists(db, "SELECT 1 FROM study_set WHERE id=?");
        exists.bind(1, request.at("id").get<std::string>());
        if (exists.row()) throw Failure(HASU_CONFLICT, "study set already exists");
        return study(db, "study.save", request, progress);
    }
    if (op == "workspace.inspect" || op == "workspace.backup")
        return protect(request, op == "workspace.backup", progress);
    if (op == "study.save" || op == "study.get" || op == "study.list" || op == "study.delete")
        return study(db, op, request, progress);
    if (op == "exam.practice") return practice(db, request, progress);
    if (op == "review.due") return due(db, request, progress);
    if (op == "attempt.page") return attempts(db, request, progress);
    if (op == "question.page") return page(db, request, progress, false, false);
    if (op == "question.patch" || op == "question.revise" || op == "question.revisions" ||
        op == "question.delete" || op == "question.restore")
        return revisions(db, request, op, progress);
    if (op == "workspace.summary") {
        Statement count(db, "SELECT count(*) FROM question WHERE deleted=0");
        count.row();
        Statement latest(db, "SELECT result FROM session WHERE result IS NOT NULL "
                             "ORDER BY json_extract(result,'$.completedAt') DESC,completion_order DESC LIMIT 1");
        return {{"questionCount", count.integer(0)}, {"lastResult", latest.row() ? latest.json(0) : Json(nullptr)}};
    }
    if (op == "question.import" || op == "question.preview")
        return import_questions(db, request, progress, op == "question.preview");
    if (op == "question.list")
        return read_bank(db, progress, false, [](const Json &) { return true; });
    if (op == "profile.save") {
        auto id = request.at("id").get<std::string>();
        require(id.find_first_not_of(" \t\r\n") != std::string::npos, "profile id cannot be empty");
        require(!request.contains("profile"), "profiles cannot reference other profiles");
        if (request.contains("format"))
            validate_settings(portable_settings(request));
        else
            validate_settings(request);
        Statement save(db, "INSERT INTO profile(id,payload) VALUES(?,?) ON CONFLICT(id) DO UPDATE SET payload=excluded.payload");
        save.bind(1, id);
        save.bind(2, request.dump());
        save.row();
        return request;
    }
    if (op == "profile.list") {
        Json profiles = Json::array();
        Statement read(db, "SELECT payload FROM profile ORDER BY id");
        while (read.row())
            profiles.push_back(read.json(0));
        return profiles;
    }
    if (op == "blueprint.allocate")
        return quotas(request);
    if (op == "exam.open") return open_exams(db, request, progress);
    if (op == "exam.maximum" || op == "exam.maximumPreview") {
        require(!request.contains("excludeSeen") || request.contains("seed"), "excludeSeen requires a seed");
        return start(db,request.at("settings"),progress,op == "exam.maximumPreview",
                     request.contains("seed") ? &request : nullptr,true);
    }
    if (op == "exam.draw" || op == "exam.drawPreview")
        return start(db, request.at("settings"), progress, op == "exam.drawPreview", &request);
    if (op == "exam.start" || op == "exam.preview")
        return start(db, request, progress, op == "exam.preview");
    if (op == "exam.complete" || op == "exam.result" || op == "exam.review" ||
        op == "exam.resume" || op == "exam.checkpoint" || op == "exam.finish")
        return session(db, request, op, progress);
    if (op == "attempt.history")
        return history(db, progress);
    if (op == "learning.hierarchy") return hierarchy(db,request,progress);
    if (op == "learning.evidence") return evidence(db, request, progress);
    if (op == "review.workload") return workload(db, request, progress);
    if (op == "learning.breakdown") return breakdown(db, request, progress);
    if (op == "learning.analytics")
        return analytics(db, progress);
    if (op == "review.schedule")
        return schedule(request);
    if (op == "review.record") {
        auto row = nonnegative_integer(request.at("row"));
        check_active(db, row);
        Statement read(db, "SELECT payload FROM review WHERE question=?");
        read.bind(1, row);
        auto input = request;
        input["previous"] = read.row() ? read.json(0) : Json::object();
        auto next = schedule(input);
        Statement save(db, "INSERT INTO review VALUES(?,?) ON CONFLICT(question) DO UPDATE SET payload=excluded.payload");
        save.bind(1, row);
        save.bind(2, next.dump());
        save.row();
        return next;
    }
    if (op == "concept.link") {
        auto first = nonnegative_integer(request.at("first"));
        auto second = nonnegative_integer(request.at("second"));
        require(first != second, "concept link requires two distinct rows");
        check_active(db, first);
        check_active(db, second);
        Statement save(db, "INSERT INTO concept VALUES(?,?) ON CONFLICT DO NOTHING");
        save.bind(1, std::min(first, second));
        save.bind(2, std::max(first, second));
        save.row();
        return {{"linked", true}};
    }
    if (op == "concept.exact") {
        auto rows = read_bank(db, progress, true, eligible);
        std::map<std::string, Json> groups;
        for (const auto &row : rows) {
            const auto &item = row.at("question");
            auto options = choices(item);
            auto answers = key(item);
            if (!options.empty()) {
                for (auto &answer : answers)
                    answer = options.at(answer.get<size_t>());
            }
            std::sort(options.begin(), options.end());
            std::sort(answers.begin(), answers.end());
            auto identity = Json::array({kind(item), item.at("exam"), item.at("section"), item.at("topic"),
                                         item.at("prompt"), item.at("scenario"), options, answers,
                                         item.value("tolerance", 0.000001), item.at("rubric")}).dump();
            groups[identity].push_back(row.at("row"));
        }
        Json matches = Json::array();
        for (const auto &[identity, members] : groups) {
            if (members.size() > 1)
                matches.push_back(members);
        }
        return matches;
    }
    if (op == "concept.list") {
        Statement read(db, "SELECT first,second FROM concept JOIN question a ON a.id=first "
                           "JOIN question b ON b.id=second WHERE a.deleted=0 AND b.deleted=0 ORDER BY first,second");
        Json links = Json::array();
        while (read.row())
            links.push_back({read.integer(0), read.integer(1)});
        return links;
    }
    throw Failure(HASU_NOT_FOUND, "unknown operation");
}

char *duplicate(const char *value) {
    auto length = std::strlen(value) + 1;
    auto buffer = static_cast<char *>(std::malloc(length));
    if (buffer)
        std::memcpy(buffer, value, length);
    return buffer;
}

template<class Action>
hasu_status boundary(char **error, Action action) noexcept {
    if (error)
        *error = nullptr;
    try {
        action();
        return HASU_OK;
    } catch (const Failure &failure) {
        if (error)
            *error = duplicate(failure.what());
        return failure.status;
    } catch (const Json::exception &failure) {
        // Library parse diagnostics can include the caller's entire input token.
        if (error) {
            const char *message = failure.id == 101 ? "malformed JSON or invalid UTF-8" :
                                  failure.id == 403 ? "missing required field" :
                                  failure.id == 406 ? "number outside supported range" :
                                  "invalid JSON type, encoding or value";
            *error = duplicate(message);
        }
        return HASU_INVALID;
    } catch (...) {
        if (error)
            *error = duplicate("internal failure");
        return HASU_INTERNAL;
    }
}
}

uint32_t hasu_abi_version(void) { return 1; }
const char *hasu_version(void) { return HASU_VERSION; }

hasu_status hasu_open(const char *path, hasu_workspace **workspace, char **error) {
    if (workspace)
        *workspace = nullptr;
    return boundary(error, [&] {
        require(path && *path && workspace, "path and workspace output required");
        auto result = std::make_unique<hasu_workspace>();
        connect(*result, path, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
        if (sqlite3_db_readonly(result->db, "main") != 0)
            throw Failure(HASU_STORAGE, "workspace is read-only");
        sqlite3_randomness(sizeof(result->instance), &result->instance);
        check(result->db, sqlite3_create_function_v2(result->db, "hasu_fold", 1,
              SQLITE_UTF8 | SQLITE_DETERMINISTIC | SQLITE_DIRECTONLY, nullptr, fold_text, nullptr, nullptr, nullptr));
        check(result->db, sqlite3_create_function_v2(result->db, "hasu_eligible", 1,
              SQLITE_UTF8 | SQLITE_DETERMINISTIC | SQLITE_DIRECTONLY, nullptr, eligible_sql, nullptr, nullptr, nullptr));
        initialize(result->db);
        *workspace = result.release();
    });
}

hasu_status hasu_call(hasu_workspace *workspace, const char *operation, const char *request_json,
                     hasu_progress callback, void *context, char **response_json, char **error) {
    if (response_json)
        *response_json = nullptr;
    return boundary(error, [&] {
        require(workspace && operation && request_json && response_json && response_json != error, "invalid call arguments");
        const std::string_view op(operation);
        Progress progress{callback, context};
        if (op == "question.inspectImport") {
            auto report = inspect_import(workspace->db, request_json, progress);
            *response_json = duplicate(report.dump().c_str());
            if (!*response_json) throw std::bad_alloc();
            return;
        }
        const bool importing = op == "question.import" || op == "question.preview";
        if (importing) progress.report(0, 0);
        const auto input = importing ? parse_import(request_json, progress) : parse_json(request_json);
        const bool write = op == "question.bulkApply" || op == "question.bulkUndo" ||
                           op == "study.create" || op == "study.replace" || op == "study.remove" ||
                           op == "question.patch" || op == "question.revise" || op == "question.delete" || op == "question.restore" ||
                           op == "study.save" || op == "study.delete" || op == "exam.practice" ||
                           op == "question.import" || op == "profile.save" || op == "exam.start" ||
                           op == "exam.maximum" || op == "exam.draw" || op == "exam.checkpoint" || op == "exam.finish" ||
                           op == "exam.complete" || op == "review.record" || op == "concept.link";
        Transaction transaction(workspace->db, write);
        Output buffer(nullptr, &std::free);
        if (op == "question.export")
            buffer = export_questions(workspace->db, progress);
        else
            buffer.reset(duplicate(dispatch(*workspace, op, input, progress).dump().c_str()));
        if (!buffer)
            throw std::bad_alloc();
        transaction.commit();
        *response_json = buffer.release();
    });
}

void hasu_close(hasu_workspace *workspace) { delete workspace; }
void hasu_free(char *buffer) { std::free(buffer); }
