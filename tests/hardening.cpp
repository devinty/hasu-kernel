#include "hasu_kernel.h"
#include <sqlite3.h>
#include <nlohmann/json.hpp>
#include <atomic>
#include <barrier>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <thread>

using Json = nlohmann::json;
using Workspace = std::unique_ptr<hasu_workspace, decltype(&hasu_close)>;

#define CHECK(value) do { if (!(value)) throw std::runtime_error(#value); } while (false)

Workspace open(const std::string &path) {
    hasu_workspace *raw = nullptr;
    CHECK(hasu_open(path.c_str(), &raw, nullptr) == HASU_OK);
    return {raw, &hasu_close};
}

Json call(hasu_workspace *db, const char *op, const std::string &input,
          hasu_status expected = HASU_OK, hasu_progress progress = nullptr) {
    char *raw = nullptr, *message = nullptr;
    auto status = hasu_call(db, op, input.c_str(), progress, nullptr, &raw, &message);
    std::unique_ptr<char, decltype(&hasu_free)> output(raw, &hasu_free), error(message, &hasu_free);
    if (status != expected)
        std::cerr << op << ": " << status << " " << (message ? message : "") << '\n';
    CHECK(status == expected);
    CHECK((status == HASU_OK && raw && !message) || (status != HASU_OK && !raw && message));
    return raw ? Json::parse(raw) : Json(nullptr);
}

int32_t cancel(void *, uint64_t done, uint64_t) { return done == 1; }

void sql(const std::string &path, const char *statement) {
    sqlite3 *raw = nullptr;
    auto status = sqlite3_open(path.c_str(), &raw);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, &sqlite3_close);
    CHECK(status == SQLITE_OK);
    CHECK(sqlite3_exec(db.get(), statement, nullptr, nullptr, nullptr) == SQLITE_OK);
}

// Recreate a schema 2 workspace before changing historical timestamps.
void legacy(const std::string &path) {
    sql(path, "DROP TABLE archive; DROP TABLE evidence; DROP TABLE calibration; DROP INDEX concept_second;"
              "DROP INDEX question_exam; DROP INDEX question_topic; DROP INDEX question_section;"
              "DROP INDEX question_prompt; DROP INDEX question_type;"
              "ALTER TABLE question DROP COLUMN exam; ALTER TABLE question DROP COLUMN section;"
              "ALTER TABLE question DROP COLUMN topic; ALTER TABLE question DROP COLUMN type;"
              "ALTER TABLE question DROP COLUMN prompt; ALTER TABLE question DROP COLUMN revision;"
              "PRAGMA user_version=2;");
}

int main() try {
    const auto token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = (std::filesystem::temp_directory_path() /
                       ("hasu-hardening-" + std::to_string(token) + ".sqlite3")).string();
    struct Cleanup {
        std::string path;
        ~Cleanup() { std::error_code error; std::filesystem::remove(path, error); }
    } cleanup{path};
    char *error = nullptr, *result = nullptr;
    hasu_workspace *invalid = nullptr;
    CHECK(hasu_open(nullptr, &invalid, &error) == HASU_INVALID);
    CHECK(!invalid && error);
    hasu_free(error);
    CHECK(hasu_call(nullptr, "question.list", "{}", nullptr, nullptr, &result, nullptr) == HASU_INVALID);
    CHECK(!result);
    auto db = open(path);
    CHECK(hasu_call(db.get(), nullptr, "{}", nullptr, nullptr, &result, nullptr) == HASU_INVALID);
    CHECK(hasu_call(db.get(), "question.list", nullptr, nullptr, nullptr, &result, nullptr) == HASU_INVALID);
    CHECK(hasu_call(db.get(), "question.list", "{}", nullptr, nullptr, nullptr, nullptr) == HASU_INVALID);
    call(db.get(), "unknown", "{}", HASU_NOT_FOUND);
    for (auto malformed : {"{", "[]", "[null]", "[{\"prompt\":\"valid\"},{\"prompt\":\"\"}]",
                           "[{\"prompt\":\"valid\"},{\"prompt\":\"bad\",\"type\":\"unknown\"}]",
                           "prompt,type\n\"unterminated,fill\n", "prompt,type\nvalid,fill,extra\n"})
        call(db.get(), "question.import", malformed, HASU_INVALID);
    call(db.get(), "question.import", R"([{"prompt":"valid"},{"prompt":"next"}])", HASU_CANCELLED, cancel);
    CHECK(call(db.get(), "question.list", "{}").empty());
    const auto bank = Json::parse(R"({"questions":[{"uid":"same","prompt":"  Line\n字  ","choices":["A","B"],
        "section":"A","topic":"T","correct":[1],"explanation":"  Original  ","opaque":[false,null,{"x":3}]},
        {"uid":"same","prompt":"Other","section":"B","choices":["B","C"],"correct":[0]}]})");
    call(db.get(), "question.import", bank.dump());
    CHECK(call(db.get(), "question.export", "{}") == bank);
    call(db.get(), "question.export", "{}", HASU_CANCELLED, cancel);
    call(db.get(), "profile.save", R"({"id":"valid","count":1})");
    for (auto invalidProfile : {R"({"id":" "})", R"({"id":"valid","count":1.5})", R"({"id":"valid","count":4294967297})",
            R"({"id":"valid","marking":{"wrong":-1}})", R"({"id":"valid","types":["unknown"]})",
            R"({"id":"valid","count":2,"groups":[{"section":"A","quota":1}],"mode":"manual"})",
            R"({"id":"valid","count":2,"groups":[{"section":"A","weight":0}],"mode":"weighted"})",
            R"({"id":"valid","format":"fancy.ai-exam-profile","schemaVersion":99})"})
        call(db.get(), "profile.save", invalidProfile, HASU_INVALID);
    CHECK(call(db.get(), "profile.list", "{}") == Json::parse(R"([{"id":"valid","count":1}])"));

    for (int i = 0; i < 3; ++i)
        call(db.get(), "exam.start", R"({"section":"A"})");
    const auto complete = [&](int id, int selection) {
        call(db.get(), "exam.complete", Json{{"session", id}, {"responses", {{{"selection", {selection}}}}}}.dump());
    };
    complete(3, 0);
    complete(2, 1);
    complete(1, 1);
    auto history = call(db.get(), "attempt.history", "{}");
    CHECK(history.at(0).at("session") == 3 && history.at(2).at("session") == 1);
    CHECK(call(db.get(), "learning.analytics", "{}").at("twoSuccessStreakRows") == 1);
    db.reset();
    legacy(path);
    // A late DDL conflict must leave schema 2 intact for a subsequent retry.
    sql(path, "CREATE INDEX question_prompt ON question(payload)");
    CHECK(hasu_open(path.c_str(), &invalid, nullptr) == HASU_STORAGE && !invalid);
    sql(path, "DROP INDEX question_prompt; UPDATE session SET result=json_set(result,'$.completedAt',1000);");
    db = open(path);
    history = call(db.get(), "attempt.history", "{}");
    CHECK(history.at(0).at("session") == 3 && history.at(2).at("session") == 1);
    db.reset();
    legacy(path);
    sql(path, "UPDATE session SET result=json_set(result,'$.completedAt',CASE id WHEN 3 THEN 1000 ELSE 86402000 END);");
    db = open(path);
    CHECK(call(db.get(), "learning.analytics", "{}").at("retention") == Json({{"graded", 1}, {"correct", 1}}));
    CHECK(call(db.get(), "exam.start", R"({"adaptive":true})").at("questions").at(0).at("prompt") == "Other");

    // Force the legacy tie path: schema 1 could only reconstruct an ID tie-break.
    db.reset();
    legacy(path);
    sql(path, "DROP INDEX session_chronology; DROP INDEX session_completion_order;"
              "ALTER TABLE session DROP COLUMN completion_order; PRAGMA user_version=1;");
    db = open(path);
    CHECK(call(db.get(), "question.export", "{}") == bank);
    CHECK(call(db.get(), "attempt.history", "{}").at(0).at("session") == 3);
    CHECK(call(db.get(), "workspace.summary", "{}").at("questionCount") == 2);

    std::barrier start(2);
    std::atomic<int> writes = 0;
    auto worker = [&] {
        start.arrive_and_wait();
        try {
            auto local = open(path);
            for (int i = 0; i < 20; ++i) {
                call(local.get(), "question.import", R"({"prompt":"Parallel write"})");
                ++writes;
            }
        } catch (const std::exception &failure) { std::cerr << failure.what() << '\n'; }
    };
    std::jthread first(worker), second(worker);
    first.join();
    second.join();
    CHECK(writes == 40);
    CHECK(call(db.get(), "workspace.summary", "{}").at("questionCount") == 42);
    CHECK(call(db.get(), "question.export", "{}").at("questions").at(0) == bank.at("questions").at(0));
    auto firstPage = call(db.get(), "question.page", R"({"limit":1})");
    CHECK(firstPage["next"] == 1 && firstPage["items"][0]["question"] == bank["questions"][0]);
    auto last = call(db.get(), "question.page", R"({"after":1,"search":"oth","section":"B","type":"choice"})");
    CHECK(last["next"].is_null() && last["items"].size() == 1 && last["items"][0]["row"] == 2);
    CHECK(call(db.get(), "question.page", R"({"search":"%"})")["items"].empty());
    call(db.get(), "question.page", R"({"limit":0})", HASU_INVALID);
    call(db.get(), "question.page", "{}", HASU_CANCELLED, cancel);
    auto edit = R"({"row":1,"revision":1,"question":{"uid":"same","prompt":"Updated","type":"descriptive"}})";
    call(db.get(), "exam.start", R"({"section":"A"})");
    call(db.get(), "question.revise", edit, HASU_CANCELLED, cancel);
    CHECK(call(db.get(), "question.revisions", R"({"row":1})").size() == 1);
    CHECK(call(db.get(), "question.revise", edit)["revision"] == 2);
    call(db.get(), "question.revise", edit, HASU_CONFLICT);
    db.reset();
    db = open(path);
    auto versions = call(db.get(), "question.revisions", R"({"row":1})");
    CHECK(versions.size() == 2 && versions[0]["question"] == bank["questions"][0]);
    CHECK(call(db.get(), "question.page", R"({"search":"Updated"})")["items"][0]["revision"] == 2);
    auto submit = R"({"session":5,"responses":[{"selection":[1],"confidence":"Certain"}]})";
    call(db.get(), "exam.complete", submit, HASU_CANCELLED, cancel);
    CHECK(call(db.get(), "learning.analytics", "{}")["graded"] == 3);
    CHECK(call(db.get(), "exam.complete", submit)["correct"] == 1);
    db.reset();
    db = open(path);
    auto stats = call(db.get(), "learning.analytics", "{}");
    CHECK(stats["graded"] == 4 && stats["confidence"]["Certain"]["correct"] == 1);
    call(db.get(), "question.import", R"([{"prompt":"quoted ],\"["},])", HASU_INVALID);
    CHECK(call(db.get(), "workspace.summary", "{}")["questionCount"] == 42);
    return 0;
} catch (const std::exception &failure) {
    std::cerr << failure.what() << '\n';
    return 1;
}
