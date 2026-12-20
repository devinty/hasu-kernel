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
    Json json(int column) {
        const auto *data = reinterpret_cast<const char *>(sqlite3_column_text(stmt, column));
        const auto length = sqlite3_column_bytes(stmt, column);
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
    void report(uint64_t completed, uint64_t total) const {
        if (callback && callback(context, completed, total))
            throw Failure(HASU_CANCELLED, "operation cancelled");
    }
};

void check_schema(sqlite3 *db) {
    // Resolve required columns before accepting a workspace or committing an upgrade.
    Statement questions(db, "SELECT id,payload,projection,context FROM question LIMIT 0");
    Statement profiles(db, "SELECT id,payload FROM profile LIMIT 0");
    Statement sessions(db, "SELECT id,snapshot,result,responses,completion_order FROM session LIMIT 0");
    Statement reviews(db, "SELECT question,payload FROM review LIMIT 0");
    Statement concepts(db, "SELECT first,second FROM concept LIMIT 0");
}

void initialize(sqlite3 *db) {
    Transaction transaction(db, true);
    Statement id(db, "PRAGMA application_id");
    Statement version(db, "PRAGMA user_version");
    id.row();
    version.row();
    const auto appId = id.integer(0);
    const auto schema = version.integer(0);
    if (appId == 1212240725 && schema == 2) {
        check_schema(db);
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
    } else if (appId != 1212240725 || schema != 1) {
        throw Failure(HASU_CONFLICT, "unknown workspace format or schema version");
    }
    exec(db, "ALTER TABLE session ADD COLUMN completion_order INTEGER;"
             "UPDATE session SET completion_order=id WHERE result IS NOT NULL;"
             "CREATE UNIQUE INDEX session_completion_order ON session(completion_order) WHERE completion_order IS NOT NULL;"
             "CREATE INDEX session_chronology ON session(json_extract(result,'$.completedAt'),completion_order)"
             " WHERE result IS NOT NULL;"
             "PRAGMA user_version=2;");
    check_schema(db);
    transaction.commit();
}

template<class Accept>
Json read_bank(sqlite3 *db, const Progress &progress, bool projected, Accept accept, size_t limit = 0) {
    Statement count(db, "SELECT count(*) FROM question");
    count.row();
    auto total = count.integer(0);
    progress.report(0, total);
    Statement read(db, projected ? "SELECT id,projection FROM question ORDER BY id"
                                 : "SELECT id,payload FROM question ORDER BY id");
    Json rows = Json::array();
    uint64_t scanned = 0;
    while (read.row()) {
        auto item = read.json(1);
        if (!item.is_object())
            throw Failure(HASU_STORAGE, "invalid question record");
        if (accept(item))
            rows.push_back({{"row", read.integer(0)}, {"question", std::move(item)}});
        progress.report(++scanned, total);
        if (limit && rows.size() == limit)
            break;
    }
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

Json import_questions(sqlite3 *db, const Json &input, const Progress &progress) {
    struct Row { Json original, projection, context; };
    std::vector<Row> rows;
    auto collect = [&](auto &&visit, const Json &node, const Json &context, int depth) -> void {
        require(depth < 128, "question collection nesting is too deep");
        require(node.is_array() || node.is_object(), "question collection contains a non-object");
        if (node.is_array()) {
            for (const auto &child : node)
                visit(visit, child, context, depth + 1);
            return;
        }
        auto projection = project_question(node);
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
        rows.push_back({node, std::move(projection), std::move(inherited)});
    };
    progress.report(0, 0);
    collect(collect, input, Json::object(), 0);
    require(!rows.empty(), "expected a nonempty question bank");
    Statement insert(db, "INSERT INTO question(payload,projection,context) VALUES(?,?,?)");
    progress.report(0, rows.size());
    size_t added = 0;
    for (const auto &row : rows) {
        validate_question(row.projection);
        insert.bind(1, row.original.dump());
        insert.bind(2, row.projection.dump());
        insert.bind(3, row.context.dump());
        insert.row();
        insert.reset();
        progress.report(++added, rows.size());
    }
    return {{"added", added}};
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
}

template<class Visit>
void each_attempt(sqlite3 *db, const Progress &progress, Visit visit) {
    Statement count(db, "SELECT count(*) FROM session WHERE result IS NOT NULL");
    count.row();
    auto total = count.integer(0);
    progress.report(0, total);
    uint64_t done = 0;
    Statement read(db, "SELECT id,result,responses,snapshot FROM session WHERE result IS NOT NULL "
                       "ORDER BY json_extract(result,'$.completedAt'),completion_order");
    while (read.row()) {
        auto snapshot = read.json(3);
        check_snapshot(snapshot);
        auto result = read.json(1);
        auto responses = read.json(2);
        const auto &rows = snapshot.at("rows");
        if (!result.contains("states") || !result.at("states").is_array() ||
            result.at("states").size() != rows.size() || !responses.is_array() || responses.size() != rows.size())
            throw Failure(HASU_STORAGE, "inconsistent attempt lengths");
        try {
            nonnegative_integer(result.at("completedAt"));
            for (const auto &row : rows)
                nonnegative_integer(row);
            visit(Json{{"session", read.integer(0)}, {"result", result}, {"responses", responses}, {"rows", rows}});
        } catch (const Json::exception &) {
            throw Failure(HASU_STORAGE, "invalid attempt data");
        } catch (const Failure &failure) {
            throw Failure(HASU_STORAGE, failure.what());
        }
        progress.report(++done, total);
    }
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
    auto accept = [&](const Json &item) {
        bool allowed = types.empty() || std::find(types.begin(), types.end(), kind(item)) != types.end();
        if (!allowed && kind(item) == "truefalse")
            allowed = std::find(types.begin(), types.end(), "choice") != types.end();
        return allowed && matches(item, settings, "exam") && matches(item, settings, "section") &&
               matches(item, settings, "topic") && eligible(item);
    };
    const bool adaptive = settings.value("adaptive", false);
    const auto limit = adaptive || settings.contains("groups") ? 0 : count;
    auto rows = read_bank(db, progress, true, accept, limit);
    if (adaptive) {
        std::map<int64_t, int> priority;
        each_attempt(db, {}, [&](const Json &attempt) {
            const auto &states = attempt.at("result").at("states");
            for (size_t i = 0; i < states.size(); ++i) {
                if (states[i] == "correct" || states[i] == "wrong")
                    priority[attempt.at("rows").at(i).get<int64_t>()] = states[i] == "wrong" ? 2 : 0;
            }
        });
        auto rank = [&](const Json &row) {
            auto found = priority.find(row.at("row").get<int64_t>());
            return found == priority.end() ? 1 : found->second;
        };
        std::stable_sort(rows.begin(), rows.end(), [&](const Json &a, const Json &b) { return rank(a) > rank(b); });
    }
    std::set<int64_t> used;
    Json selected = Json::array(), ids = Json::array(), view = Json::array();
    auto take = [&](int amount, const Json &filter) {
        for (const auto &row : rows) {
            if (!amount)
                break;
            const auto &question = row.at("question");
            if (!matches(question, filter, "section") || !matches(question, filter, "topic")
                || !used.insert(row.at("row").get<int64_t>()).second)
                continue;
            selected.push_back(question);
            ids.push_back(row.at("row"));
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

Json session(sqlite3 *db, const Json &request, bool complete) {
    auto id = nonnegative_integer(request.at("session"));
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
    check_snapshot(snapshot);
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
    return result;
}

Json history(sqlite3 *db, const Progress &progress) {
    Json output = Json::array();
    each_attempt(db, progress, [&](Json attempt) { output.push_back(std::move(attempt)); });
    return output;
}

Json analytics(sqlite3 *db, const Progress &progress) {
    Json calibration = Json::object();
    std::map<int64_t, int64_t> streak;
    std::map<int64_t, int64_t> lastGraded;
    int64_t correct = 0, graded = 0, mastered = 0, retained = 0, spaced = 0;
    each_attempt(db, progress, [&](const Json &attempt) {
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

Json dispatch(sqlite3 *db, std::string_view op, const Json &request, const Progress &progress) {
    if (op == "workspace.summary") {
        Statement count(db, "SELECT count(*) FROM question");
        count.row();
        Statement latest(db, "SELECT result FROM session WHERE result IS NOT NULL "
                             "ORDER BY json_extract(result,'$.completedAt') DESC,completion_order DESC LIMIT 1");
        return {{"questionCount", count.integer(0)}, {"lastResult", latest.row() ? latest.json(0) : Json(nullptr)}};
    }
    if (op == "question.import")
        return import_questions(db, request, progress);
    if (op == "question.list")
        return read_bank(db, progress, false, [](const Json &) { return true; });
    if (op == "question.export") {
        Statement count(db, "SELECT count(*) FROM question");
        count.row();
        auto total = count.integer(0);
        Statement read(db, "SELECT payload,context FROM question ORDER BY id");
        Json objects = Json::array();
        progress.report(0, total);
        while (read.row()) {
            auto original = read.json(0);
            auto context = read.json(1);
            if (context.empty()) {
                objects.push_back(std::move(original));
            } else {
                context["questions"] = Json::array({std::move(original)});
                objects.push_back(std::move(context));
            }
            progress.report(objects.size(), total);
        }
        return {{"questions", objects}};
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
        return session(db, request, op == "exam.complete");
    if (op == "attempt.history")
        return history(db, progress);
    if (op == "learning.analytics")
        return analytics(db, progress);
    if (op == "review.schedule")
        return schedule(request);
    if (op == "review.record") {
        auto row = nonnegative_integer(request.at("row"));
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
        const auto input = op == "question.import" ? parse_import(request_json) : parse_json(request_json);
        const bool write = op == "question.import" || op == "profile.save" || op == "exam.start" ||
                           op == "exam.complete" || op == "review.record" || op == "concept.link";
        Transaction transaction(workspace->db, write);
        auto output = dispatch(workspace->db, op, input, {callback, context}).dump();
        std::unique_ptr<char, decltype(&std::free)> buffer(duplicate(output.c_str()), &std::free);
        if (!buffer)
            throw std::bad_alloc();
        transaction.commit();
        *response_json = buffer.release();
    });
}

void hasu_close(hasu_workspace *workspace) { delete workspace; }
void hasu_free(char *buffer) { std::free(buffer); }
