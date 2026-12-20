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

void boundaries() {
    auto db = open(":memory:");
    for (auto input : {R"({"rating":"Good","now":1e99})", R"({"rating":"Good","now":0.5})",
                       R"({"rating":"Good","now":0,"previous":{"interval":4294967297}})"})
        call(db.get(), "review.schedule", input, HASU_INVALID);
    Json review = {{"rating", "Easy"}, {"now", 0},
                   {"previous", {{"interval", 1000000}, {"repetitions", 1000000}, {"ease", 1000}}}};
    auto next = call(db.get(), "review.schedule", review.dump());
    review["previous"] = next;
    CHECK(call(db.get(), "review.schedule", review.dump()) == next);
    call(db.get(), "blueprint.allocate", R"({"weights":[0,0],"total":1})", HASU_INVALID);
    CHECK(call(db.get(), "blueprint.allocate", R"({"weights":[0,0],"total":0})") == Json::array({0,0}));
    CHECK(call(db.get(), "blueprint.allocate", R"({"weights":[10000,10000,10000],"total":1000000})")
          == Json::array({333334,333333,333333}));
    call(db.get(), "question.import", R"([{"prompt":"Zero","type":"numeric","correct":0},
        {"prompt":"Decimal","type":"number","correct":"+1.25e1"},{"prompt":"Essay","type":"essay"}])");
    call(db.get(), "exam.start", R"({"types":["descriptive"]})", HASU_CANCELLED, cancel);
    call(db.get(), "exam.start", R"({"count":3})");
    call(db.get(), "exam.complete", R"({"session":1,"responses":[{"checked":1},{},{}]})", HASU_INVALID);
    auto result = call(db.get(), "exam.complete",
        R"({"session":1,"responses":[{"selection":["  "]},{"selection":["12.5"]},{"selection":["\u3000"]}]})");
    CHECK(result.at("states") == Json::array({"blank","correct","blank"}));
    CHECK(result.at("gradable") == 2 && result.at("points") == 1);
    call(db.get(), "exam.start", R"({"count":2,"marking":{"correct":1e308}})");
    call(db.get(), "exam.complete", R"({"session":2,"responses":[{},{}]})", HASU_INVALID);
    CHECK(call(db.get(), "attempt.history", "{}").size() == 1);
}

int main() try {
    boundaries();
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
    auto scratch = open(":memory:");
    call(scratch.get(), "question.import", R"({"prompt":"one","prompt":"two"})", HASU_INVALID);
    call(scratch.get(), "question.import", std::string(5000, '[') + "0" + std::string(5000, ']'), HASU_INVALID);
    call(scratch.get(), "question.import", "Prompt,Notes\nQ, keep  ");
    CHECK(call(scratch.get(), "question.export", "{}").at("questions").at(0).at("Notes") == " keep  ");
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
    call(db.get(), "exam.complete", R"({"session":1.9,"responses":[{"selection":[1]}]})", HASU_INVALID);
    call(db.get(), "exam.result", R"({"session":1e99})", HASU_INVALID);
    call(db.get(), "concept.link", R"({"first":1.5,"second":2})", HASU_INVALID);
    CHECK(!call(db.get(), "exam.result", R"({"session":1})").at("completed").get<bool>());
    complete(3, 0);
    complete(2, 1);
    complete(1, 1);
    auto history = call(db.get(), "attempt.history", "{}");
    CHECK(history.at(0).at("session") == 3 && history.at(2).at("session") == 1);
    CHECK(call(db.get(), "learning.analytics", "{}").at("twoSuccessStreakRows") == 1);
    db.reset();
    sql(path, "UPDATE session SET result=json_set(result,'$.completedAt',1000);");
    db = open(path);
    history = call(db.get(), "attempt.history", "{}");
    CHECK(history.at(0).at("session") == 3 && history.at(2).at("session") == 1);
    db.reset();
    sql(path, "UPDATE session SET result=json_set(result,'$.completedAt',CASE id WHEN 3 THEN 1000 ELSE 86402000 END);");
    db = open(path);
    CHECK(call(db.get(), "learning.analytics", "{}").at("retention") == Json({{"graded", 1}, {"correct", 1}}));
    CHECK(call(db.get(), "exam.start", R"({"adaptive":true})").at("questions").at(0).at("prompt") == "Other");

    // Force the legacy tie path: schema 1 could only reconstruct an ID tie-break.
    db.reset();
    sql(path, "DROP INDEX session_chronology; DROP INDEX session_completion_order;"
              "ALTER TABLE session DROP COLUMN completion_order; PRAGMA user_version=1;");
    // Fail after ALTER TABLE. A retry must still see the unmodified legacy schema.
    sql(path, "CREATE INDEX session_chronology ON session(id)");
    CHECK(hasu_open(path.c_str(), &invalid, nullptr) == HASU_STORAGE && !invalid);
    sql(path, "DROP INDEX session_chronology");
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
    // Session 4 was left open before the schema upgrade. Only one writer may complete it.
    std::barrier submit(2);
    auto finish = [&](hasu_status &status) {
        auto local = open(path);
        submit.arrive_and_wait();
        char *output = nullptr;
        status = hasu_call(local.get(), "exam.complete", R"({"session":4,"responses":[{}]})",
                           nullptr, nullptr, &output, nullptr);
        hasu_free(output);
    };
    hasu_status a = HASU_INTERNAL, b = HASU_INTERNAL;
    std::jthread left(finish, std::ref(a)), right(finish, std::ref(b));
    left.join();
    right.join();
    CHECK((a == HASU_OK && b == HASU_CONFLICT) || (b == HASU_OK && a == HASU_CONFLICT));
    CHECK(call(db.get(), "attempt.history", "{}").size() == 4);
    db.reset();
    sql(path, "UPDATE session SET responses=NULL WHERE id=1;");
    db = open(path);
    call(db.get(), "attempt.history", "{}", HASU_STORAGE);
    db.reset();
    sql(path, "UPDATE session SET responses='[]' WHERE id=1;");
    db = open(path);
    call(db.get(), "learning.analytics", "{}", HASU_STORAGE);
    call(db.get(), "exam.start", R"({"adaptive":true})", HASU_STORAGE);
    db.reset();
    sql(path, "UPDATE question SET payload='{}'||char(0)||'junk' WHERE id=1;");
    db = open(path);
    call(db.get(), "question.export", "{}", HASU_STORAGE);
    db.reset();
    sql(path, "DROP TABLE review;");
    CHECK(hasu_open(path.c_str(), &invalid, nullptr) == HASU_STORAGE && !invalid);
    sql(path, "PRAGMA user_version=99;");
    CHECK(hasu_open(path.c_str(), &invalid, nullptr) == HASU_CONFLICT && !invalid);
    return 0;
} catch (const std::exception &failure) {
    std::cerr << failure.what() << '\n';
    return 1;
}
