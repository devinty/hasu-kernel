#include "engine.hpp"
#include <sqlite3.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <string_view>

struct hasu_workspace {
    sqlite3 *db = nullptr;
    ~hasu_workspace() { sqlite3_close(db); }
};

namespace {
using namespace hasu;

void check(sqlite3 *db, int code) {
    if (code == SQLITE_INTERRUPT)
        throw Failure(HASU_CANCELLED, "operation cancelled");
    if (code != SQLITE_OK)
        throw Failure(HASU_STORAGE, sqlite3_errmsg(db));
}

void exec(sqlite3 *db, const char *sql) {
    check(db, sqlite3_exec(db, sql, nullptr, nullptr, nullptr));
}

class Statement {
    sqlite3 *db;
    sqlite3_stmt *stmt = nullptr;
public:
    Statement(sqlite3 *db, const char *sql) : db(db) {
        check(db, sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    }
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
    std::string text(int column) {
        auto value = reinterpret_cast<const char *>(sqlite3_column_text(stmt, column));
        if (!value) throw std::bad_alloc();
        return {value, static_cast<size_t>(sqlite3_column_bytes(stmt, column))};
    }
    Json json(int column) {
        return Json::parse(reinterpret_cast<const char *>(sqlite3_column_text(stmt, column)));
    }
};

class Transaction {
    sqlite3 *db;
    bool active = true;
public:
    Transaction(sqlite3 *db, bool write) : db(db) { exec(db, write ? "BEGIN IMMEDIATE" : "BEGIN"); }
    ~Transaction() {
        if (active)
            sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
    }
    void commit() {
        exec(db, "COMMIT");
        active = false;
    }
};

struct Progress {
    hasu_progress callback;
    void *context;
    mutable uint64_t done = 0, expected = 0;
    void report(uint64_t completed, uint64_t total) const {
        done = completed;
        expected = total;
        if (callback && callback(context, completed, total))
            throw Failure(HASU_CANCELLED, "operation cancelled");
    }
};

// Poll even when SQLite is scanning or sorting without producing rows.
struct SqlPoll {
    sqlite3 *db;
    SqlPoll(sqlite3 *db, Progress &progress) : db(db) {
        if (progress.callback)
            sqlite3_progress_handler(db, 4096, [](void *arg) -> int {
                auto &p = *static_cast<Progress *>(arg);
                return p.callback(p.context, p.done, p.expected) != 0;
            }, &progress);
    }
    ~SqlPoll() { sqlite3_progress_handler(db, 0, nullptr, nullptr); }
};

void record(sqlite3 *db, const Json &rows, const Json &result, const Json &responses, const Progress &progress) {
    Statement update(db, R"(
        INSERT INTO evidence VALUES(?,1,?,?,?,?,0,0)
        ON CONFLICT(question) DO UPDATE SET
          graded=graded+1, correct=correct+excluded.correct, latest=excluded.latest,
          streak=CASE WHEN excluded.latest=0 THEN 0 ELSE streak+excluded.streak END,
          spaced=spaced+(excluded.at_ms-at_ms>=86400000),
          retained=retained+(excluded.at_ms-at_ms>=86400000)*excluded.latest,
          at_ms=excluded.at_ms)");
    Statement bin(db, "INSERT INTO calibration VALUES(?,1,?) ON CONFLICT(confidence) DO UPDATE SET "
                      "graded=graded+1,correct=correct+excluded.correct");
    const auto &states = result.at("states");
    for (size_t i = 0; i < states.size(); ++i) {
        progress.report(i, states.size());
        bool correct = states[i] == "correct";
        if (!correct && states[i] != "wrong") continue;
        auto confidence = responses.at(i).value("confidence", std::string());
        update.bind(1, rows.at(i).get<int64_t>());
        update.bind(2, correct);
        update.bind(3, correct);
        update.bind(4, correct && confidence != "Guessing");
        update.bind(5, result.at("completedAt").get<int64_t>());
        update.row();
        update.reset();
        if (!confidence.empty()) {
            bin.bind(1, confidence);
            bin.bind(2, correct);
            bin.row();
            bin.reset();
        }
    }
    progress.report(states.size(), states.size());
}

void rebuild(sqlite3 *db, const Progress &progress) {
    exec(db, "DELETE FROM evidence; DELETE FROM calibration");
    Statement read(db, "SELECT json_extract(snapshot,'$.rows'),result,responses FROM session "
                       "WHERE result IS NOT NULL ORDER BY json_extract(result,'$.completedAt'),completion_order");
    while (read.row())
        record(db, read.json(0), read.json(1), read.json(2), progress);
}

void initialize(sqlite3 *db) {
    Transaction transaction(db, true);
    Statement id(db, "PRAGMA application_id");
    Statement version(db, "PRAGMA user_version");
    id.row();
    version.row();
    const auto appId = id.integer(0);
    const auto schema = version.integer(0);
    if (appId == 1212240725 && schema == 3) {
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
    } else if (appId != 1212240725 || (schema != 1 && schema != 2)) {
        throw Failure(HASU_CONFLICT, "unknown workspace format or schema version");
    }
    if (schema < 2) {
        exec(db, "ALTER TABLE session ADD COLUMN completion_order INTEGER;"
             "UPDATE session SET completion_order=id WHERE result IS NOT NULL;"
             "CREATE UNIQUE INDEX session_completion_order ON session(completion_order) WHERE completion_order IS NOT NULL;"
             "CREATE INDEX session_chronology ON session(json_extract(result,'$.completedAt'),completion_order)"
             " WHERE result IS NOT NULL;"
             "PRAGMA user_version=2;");
    }
    exec(db, R"(
        ALTER TABLE question ADD COLUMN revision INTEGER NOT NULL DEFAULT 1;
        CREATE TABLE archive(question INTEGER REFERENCES question(id), revision INTEGER NOT NULL,
            payload TEXT NOT NULL, PRIMARY KEY(question,revision)) WITHOUT ROWID;
        CREATE TABLE evidence(question INTEGER PRIMARY KEY REFERENCES question(id), graded INTEGER NOT NULL,
            correct INTEGER NOT NULL, latest INTEGER NOT NULL, streak INTEGER NOT NULL, at_ms INTEGER NOT NULL,
            spaced INTEGER NOT NULL, retained INTEGER NOT NULL);
        CREATE TABLE calibration(confidence TEXT PRIMARY KEY, graded INTEGER NOT NULL, correct INTEGER NOT NULL);
        CREATE INDEX concept_second ON concept(second);
        PRAGMA user_version=3;
    )");
    for (auto field : {"exam", "section", "topic", "type", "prompt"}) {
        std::string name(field);
        auto sql = "ALTER TABLE question ADD COLUMN " + name +
            " TEXT GENERATED ALWAYS AS (json_extract(projection,'$." + name + "')) VIRTUAL;"
            "CREATE INDEX question_" + name + " ON question(" + name +
            (name == "prompt" ? " COLLATE NOCASE" : "") + ")";
        exec(db, sql.c_str());
    }
    rebuild(db, {});
    transaction.commit();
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

Json import_questions(sqlite3 *db, std::string_view input, const Progress &progress) {
    Statement insert(db, "INSERT INTO question(payload,projection,context) VALUES(?,?,?)");
    size_t added = 0, total = 0;
    bool counting = progress.callback != nullptr;
    auto collect = [&](auto &&visit, const Json &node, const Json &context, int depth) -> void {
        require(depth < 128, "question collection nesting is too deep");
        require(node.is_array() || node.is_object(), "question collection contains a non-object");
        if (node.is_array()) {
            for (const auto &child : node)
                visit(visit, child, context, depth + 1);
            return;
        }
        auto projection = project_question(node);
        if (counting && !projection.is_null()) {
            ++total;
            progress.report(0, 0);
            return;
        }
        auto inherited = Json::object();
        if (projection.is_null()) {
            auto fields = project_context(node);
            for (const auto *field : {"exam", "section", "topic", "scenario"}) {
                if (fields.at(field) != "")
                    inherited[field] = fields.at(field);
                else if (context.contains(field))
                    inherited[field] = context.at(field);
            }
            if (node.contains("questions")) {
                visit(visit, node.at("questions"), inherited, depth + 1);
            } else {
                bool collection = false;
                for (const auto &child : node) {
                    if (child.is_object() || child.is_array()) {
                        collection = true;
                        visit(visit, child, inherited, depth + 1);
                    }
                }
                require(collection, "expected a question or collection");
            }
            return;
        }
        for (const auto *field : {"exam", "section", "topic", "scenario"}) {
            if (projection.at(field) == "" && context.contains(field)) {
                projection[field] = context.at(field);
                inherited[field] = context.at(field);
            }
        }
        validate_question(projection);
        insert.bind(1, node.dump());
        insert.bind(2, projection.dump());
        insert.bind(3, inherited.dump());
        insert.row();
        insert.reset();
        progress.report(++added, total);
    };
    auto consume = [&](const Json &node) { collect(collect, node, Json::object(), 0); };
    auto poll = [&] { progress.report(added, total); };
    poll();
    if (counting) {
        parse_import(input, consume, poll);
        counting = false;
        poll();
    }
    parse_import(input, consume, poll);
    require(added != 0, "expected a nonempty question bank");
    return {{"added", added}};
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

Json start(sqlite3 *db, const Json &request, const Progress &progress) {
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
    bool adaptive = settings.value("adaptive", false);
    std::set<int64_t> used;
    uint64_t scanned = 0;
    progress.report(0, 0);
    Json selected = Json::array(), ids = Json::array(), view = Json::array();
    auto take = [&](int amount, const Json &filter) {
        if (!amount) return;
        std::string sql = "SELECT q.id,q.projection FROM question q ";
        if (adaptive) sql += "LEFT JOIN evidence e ON e.question=q.id ";
        sql += "WHERE 1";
        std::vector<std::string> params;
        for (const auto *source : {static_cast<const Json *>(&settings), &filter}) {
            for (auto field : {"exam", "section", "topic"}) {
                if (source == &filter && std::string_view(field) == "exam") continue;
                if (source->contains(field)) {
                    sql += std::string(" AND q.") + field + "=?";
                    params.push_back(source->at(field).get<std::string>());
                }
            }
        }
        sql += adaptive ? " ORDER BY coalesce(e.latest*2,1),q.id" : " ORDER BY q.id";
        Statement read(db, sql.c_str());
        int index = 1;
        for (const auto &value : params) read.bind(index++, value);
        while (amount && read.row()) {
            progress.report(++scanned, 0);
            auto id = read.integer(0);
            if (used.contains(id)) continue;
            auto question = read.json(1);
            auto type = kind(question);
            if (!types.empty() && std::find(types.begin(), types.end(), type) == types.end() &&
                !(type == "truefalse" && std::find(types.begin(), types.end(), "choice") != types.end())) continue;
            if (!eligible(question)) continue;
            used.insert(id);
            selected.push_back(question);
            ids.push_back(id);
            view.push_back(public_question(question));
            --amount;
        }
        if (amount)
            throw Failure(HASU_CONFLICT, "insufficient eligible questions for requested allocation");
    };
    if (settings.contains("groups")) {
        const auto &groups = settings.at("groups");
        auto counts = group_counts(groups, settings.value("mode", std::string("equal")), count);
        for (size_t i = 0; i < groups.size(); ++i)
            take(counts[i].get<int>(), groups[i]);
        require(selected.size() == static_cast<size_t>(count), "blueprint did not allocate all questions");
    } else {
        take(count, Json::object());
    }
    Statement save(db, "INSERT INTO session(snapshot) VALUES(?)");
    save.bind(1, Json{{"items", selected}, {"rows", ids}, {"marking", settings.value("marking", Json::object())},
                      {"settings", savedSettings}}.dump());
    save.row();
    return {{"session", sqlite3_last_insert_rowid(db)}, {"questions", view}};
}

Json session(sqlite3 *db, const Json &request, bool complete, const Progress &progress) {
    auto id = request.at("session").get<int64_t>();
    Statement read(db, "SELECT snapshot,result IS NOT NULL,result FROM session WHERE id=?");
    read.bind(1, id);
    if (!read.row())
        throw Failure(HASU_NOT_FOUND, "session not found");
    if (!complete) {
        if (!read.integer(1))
            return {{"session", id}, {"completed", false}};
        return {{"session", id}, {"completed", true}, {"result", read.json(2)}};
    }
    if (read.integer(1))
        throw Failure(HASU_CONFLICT, "session already completed");
    auto snapshot = read.json(0);
    const auto &responses = request.at("responses");
    auto result = score(snapshot.at("items"), responses, snapshot.at("marking"));
    auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    result["completedAt"] = now;
    Statement save(db, "UPDATE session SET result=?,responses=?,completion_order=(SELECT coalesce(max(completion_order),0)+1 FROM session WHERE completion_order IS NOT NULL) WHERE id=?");
    save.bind(1, result.dump());
    save.bind(2, responses.dump());
    save.bind(3, id);
    save.row();
    Statement latest(db, "SELECT json_extract(result,'$.completedAt') FROM session WHERE result IS NOT NULL "
                         "ORDER BY json_extract(result,'$.completedAt') DESC,completion_order DESC LIMIT 1");
    latest.row();
    if (latest.integer(0) > now)
        rebuild(db, progress);
    else
        record(db, snapshot.at("rows"), result, responses, progress);
    return result;
}

Json history(sqlite3 *db, const Progress &progress) {
    Statement count(db, "SELECT count(*) FROM session WHERE result IS NOT NULL");
    count.row();
    auto total = count.integer(0);
    progress.report(0, total);
    Json output = Json::array();
    Statement read(db, "SELECT id,result,responses,snapshot FROM session WHERE result IS NOT NULL ORDER BY json_extract(result,'$.completedAt'),completion_order");
    while (read.row()) {
        auto snapshot = read.json(3);
        output.push_back({{"session", read.integer(0)}, {"result", read.json(1)}, {"responses", read.json(2)},
                          {"rows", snapshot.at("rows")}});
        progress.report(output.size(), total);
    }
    return output;
}

Json analytics(sqlite3 *db, const Progress &progress) {
    progress.report(0, 0);
    Statement totals(db, "SELECT sum(graded),sum(correct),count(*),sum(streak>=2),sum(spaced),sum(retained) FROM evidence");
    totals.row();
    Json calibration = Json::object();
    Statement bins(db, "SELECT confidence,graded,correct FROM calibration ORDER BY rowid");
    while (bins.row())
        calibration[bins.text(0)] = {{"graded", bins.integer(1)}, {"correct", bins.integer(2)}};
    progress.report(1, 1);
    return {{"graded", totals.integer(0)}, {"correct", totals.integer(1)}, {"attemptedRows", totals.integer(2)},
            {"twoSuccessStreakRows", totals.integer(3)}, {"confidence", calibration},
            {"retention", {{"graded", totals.integer(4)}, {"correct", totals.integer(5)}}}};
}

std::string export_questions(sqlite3 *db, bool list, const Progress &progress) {
    Statement count(db, "SELECT count(*) FROM question");
    count.row();
    auto total = count.integer(0);
    progress.report(0, total);
    Statement read(db, "SELECT id,payload,context FROM question ORDER BY id");
    std::string out = list ? "[" : R"({"questions":[)";
    uint64_t done = 0;
    while (read.row()) {
        if (done) out += ',';
        auto context = read.text(2);
        if (list)
            out += R"({"row":)" + std::to_string(read.integer(0)) + R"(,"question":)" + read.text(1) + "}";
        else if (context == "{}")
            out += read.text(1);
        else {
            auto wrapper = read.json(2);
            wrapper["questions"] = Json::array({read.json(1)});
            out += wrapper.dump();
        }
        progress.report(++done, total);
    }
    out += list ? "]" : "]}";
    return out;
}

int64_t identifier(const Json &value) {
    require(value.is_number_integer() && value.get<int64_t>() > 0, "expected positive integer");
    return value.get<int64_t>();
}

Json page(sqlite3 *db, const Json &request, const Progress &progress) {
    require(request.is_object(), "expected page settings");
    int limit = bounded_integer(request.value("limit", Json(100)), 1, 1000);
    auto after = request.contains("after") && request.at("after") != 0 ? identifier(request.at("after")) : 0;
    std::string sql = "SELECT id,revision,payload,context FROM question WHERE id>?";
    std::vector<std::string> params;
    for (auto field : {"exam", "section", "topic", "type"}) {
        if (request.contains(field)) {
            sql += std::string(" AND ") + field + "=?";
            params.push_back(request.at(field).get<std::string>());
        }
    }
    if (request.contains("search")) {
        auto term = request.at("search").get<std::string>();
        require(term.find('\0') == term.npos, "invalid search");
        std::string pattern;
        for (char c : term) {
            if (c == '%' || c == '_' || c == '!') pattern += '!';
            pattern += c;
        }
        sql += " AND prompt LIKE ? ESCAPE '!'";
        params.push_back(pattern + "%");
    }
    sql += " ORDER BY id LIMIT ?";
    progress.report(0, 0);
    Statement read(db, sql.c_str());
    read.bind(1, after);
    int pos = 2;
    for (const auto &param : params) read.bind(pos++, param);
    read.bind(pos, limit + 1);
    Json items = Json::array(), next = nullptr;
    while (read.row()) {
        if (items.size() == static_cast<size_t>(limit)) {
            next = items.back().at("row");
            break;
        }
        items.push_back({{"row", read.integer(0)}, {"revision", read.integer(1)},
                         {"question", read.json(2)}, {"context", read.json(3)}});
        progress.report(items.size(), 0);
    }
    return {{"items", std::move(items)}, {"next", next}};
}

Json revisions(sqlite3 *db, const Json &request, bool edit, const Progress &progress) {
    auto id = identifier(request.at("row"));
    Statement current(db, "SELECT revision,payload,context FROM question WHERE id=?");
    current.bind(1, id);
    if (!current.row()) throw Failure(HASU_NOT_FOUND, "question not found");
    auto revision = current.integer(0);
    progress.report(0, revision);
    if (!edit) {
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
    if (identifier(request.at("revision")) != revision)
        throw Failure(HASU_CONFLICT, "stale question revision");
    auto original = current.json(1);
    const auto &replacement = request.at("question");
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
    Statement archive(db, "INSERT INTO archive SELECT id,revision,payload FROM question WHERE id=?");
    archive.bind(1, id);
    archive.row();
    Statement update(db, "UPDATE question SET revision=revision+1,payload=?,projection=? WHERE id=?");
    update.bind(1, replacement.dump());
    update.bind(2, projected.dump());
    update.bind(3, id);
    update.row();
    progress.report(revision, revision);
    return {{"row", id}, {"revision", revision + 1}};
}

Json dispatch(sqlite3 *db, std::string_view op, const Json &request, const Progress &progress) {
    if (op == "question.page") return page(db, request, progress);
    if (op == "question.revise" || op == "question.revisions")
        return revisions(db, request, op == "question.revise", progress);
    if (op == "workspace.summary") {
        Statement count(db, "SELECT count(*) FROM question");
        count.row();
        Statement latest(db, "SELECT result FROM session WHERE result IS NOT NULL "
                             "ORDER BY json_extract(result,'$.completedAt') DESC,completion_order DESC LIMIT 1");
        return {{"questionCount", count.integer(0)}, {"lastResult", latest.row() ? latest.json(0) : Json(nullptr)}};
    }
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
    if (op == "exam.start")
        return start(db, request, progress);
    if (op == "exam.complete" || op == "exam.result")
        return session(db, request, op == "exam.complete", progress);
    if (op == "attempt.history")
        return history(db, progress);
    if (op == "learning.analytics")
        return analytics(db, progress);
    if (op == "review.schedule")
        return schedule(request);
    if (op == "review.record") {
        auto row = request.at("row").get<int64_t>();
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
        auto first = request.at("first").get<int64_t>();
        auto second = request.at("second").get<int64_t>();
        require(first != second, "concept link requires two distinct rows");
        Statement save(db, "INSERT INTO concept VALUES(?,?) ON CONFLICT DO NOTHING");
        save.bind(1, std::min(first, second));
        save.bind(2, std::max(first, second));
        save.row();
        return {{"linked", true}};
    }
    if (op == "concept.exact") {
        Statement count(db, "SELECT count(*) FROM question");
        count.row();
        uint64_t done = 0, total = count.integer(0);
        progress.report(0, total);
        Statement read(db, "SELECT id,projection FROM question ORDER BY id");
        std::map<std::string, Json> groups;
        while (read.row()) {
            auto item = read.json(1);
            progress.report(++done, total);
            if (!eligible(item))
                continue;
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
            groups[identity].push_back(read.integer(0));
        }
        Json matches = Json::array();
        for (const auto &[identity, members] : groups) {
            if (members.size() > 1)
                matches.push_back(members);
        }
        return matches;
    }
    if (op == "concept.list") {
        Statement read(db, "SELECT first,second FROM concept ORDER BY first,second");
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
        if (error)
            *error = duplicate(failure.what());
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
        auto code = sqlite3_open_v2(path, &result->db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
        if (!result->db)
            throw std::bad_alloc();
        check(result->db, code);
        check(result->db, sqlite3_busy_timeout(result->db, 5000));
        exec(result->db, "PRAGMA foreign_keys=ON");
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
        const auto input = op == "question.import" ? Json() : Json::parse(request_json);
        const bool write = op == "question.revise" || op == "question.import" || op == "profile.save" || op == "exam.start" ||
                           op == "exam.complete" || op == "review.record" || op == "concept.link";
        Transaction transaction(workspace->db, write);
        Progress progress{callback, context};
        auto db = workspace->db;
        std::string output;
        {
            SqlPoll poll(db, progress);
            if (op == "question.import")
                output = import_questions(db, request_json, progress).dump();
            else if (op == "question.export" || op == "question.list")
                output = export_questions(db, op == "question.list", progress);
            else
                output = dispatch(db, op, input, progress).dump();
        }
        std::unique_ptr<char, decltype(&std::free)> buffer(duplicate(output.c_str()), &std::free);
        if (!buffer)
            throw std::bad_alloc();
        transaction.commit();
        *response_json = buffer.release();
    });
}

void hasu_close(hasu_workspace *workspace) { delete workspace; }
void hasu_free(char *buffer) { std::free(buffer); }
