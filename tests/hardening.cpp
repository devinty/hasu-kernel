#include "hasu_kernel.h"
#include <sqlite3.h>
#include <nlohmann/json.hpp>
#include <atomic>
#include <barrier>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <thread>
#include <string_view>

#include "support.hpp"

int32_t cancel(void *, uint64_t done, uint64_t) { return done == 1; }

void sql(const std::string &path, const char *statement) {
    sqlite3 *raw = nullptr;
    auto status = sqlite3_open(path.c_str(), &raw);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, &sqlite3_close);
    CHECK(status == SQLITE_OK);
    CHECK(sqlite3_exec(db.get(), statement, nullptr, nullptr, nullptr) == SQLITE_OK);
}

void integrity(const std::string &path) {
    sqlite3 *raw = nullptr;
    auto status = sqlite3_open_v2(path.c_str(), &raw, SQLITE_OPEN_READONLY, nullptr);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, &sqlite3_close);
    CHECK(status == SQLITE_OK);
    int rows = 0;
    auto ok = [](void *context, int count, char **values, char **) {
        ++*static_cast<int *>(context);
        return count != 1 || !values[0] || std::string_view(values[0]) != "ok" ? 1 : 0;
    };
    CHECK(sqlite3_exec(raw, "PRAGMA integrity_check; PRAGMA foreign_key_check;", ok, &rows, nullptr) == SQLITE_OK);
    CHECK(rows == 1);
}

int32_t cancel_last(void *, uint64_t done, uint64_t total) {
    return total && done == total;
}

void stress_imports(const std::string &path, int size) {
    for (std::string_view format : {"array", "nested", "lines", "csv"}) {
        auto db = open(path);
        std::string records = format == "csv" ? "id,prompt,type,answer\r\n" : "";
        for (int i = 0; i < size; ++i) {
            auto prompt = "Record " + std::to_string(i) + ", 日本語";
            if (format == "csv") {
                records += std::to_string(i) + ",\"" + prompt + "\",fill,Ünicode\r\n";
            } else {
                if (i)
                    records += format == "lines" ? '\n' : ',';
                records += Json{{"id", i}, {"prompt", prompt}, {"type", "fill"}, {"answer", "Ünicode"}}.dump();
            }
        }
        if (format == "array")
            records = "[" + records + "]";
        if (format == "nested")
            records = R"({"exam":"Study","questions":[{"domain":"A","questions":[)" + records + "]}]}";
        call(db.get(), "question.import", records, HASU_CANCELLED, cancel_last);
        CHECK(call(db.get(), "workspace.summary", "{}").at("questionCount") == 0);
        CHECK(call(db.get(), "question.import", records).at("added") == size);
        auto tail = call(db.get(), "question.page", Json{{"after",size-2},{"limit",1},{"type","fill"}}.dump());
        CHECK(tail.at("next") == size-1);
        call(db.get(), "question.export", "{}", HASU_CANCELLED, cancel_last);
        if (size >= 10000 && format == "array") {
            Json rows = Json::array();
            for (int i = 10000; i > 0; --i) rows.push_back(i);
            Json set = {{"id","large"},{"rows",rows}};
            call(db.get(), "study.create", set.dump());
            CHECK(call(db.get(), "study.get", R"({"id":"large"})") == set);
            rows.push_back(10001);
            call(db.get(), "study.save", Json{{"id","large"},{"rows",rows}}.dump(), HASU_INVALID);
            CHECK(call(db.get(), "study.get", R"({"id":"large"})") == set);
            auto interrupt = [](void *context, uint64_t, uint64_t) -> int32_t {
                return ++*static_cast<int *>(context) == 2;
            };
            int calls = 0;
            char *output = nullptr;
            CHECK(hasu_call(db.get(), "question.browse", R"({"search":"no match"})", interrupt, &calls,
                            &output, nullptr) == HASU_CANCELLED && !output);
        }
        const auto bank = call(db.get(), "question.export", "{}");
        CHECK(bank.at("questions").size() == static_cast<size_t>(size));
        auto copy = open(":memory:");
        CHECK(call(copy.get(), "question.import", bank.dump()).at("added") == size);
        CHECK(call(copy.get(), "question.export", "{}") == bank);
        CHECK(call(db.get(), "exam.start", R"({"count":2})") == call(copy.get(), "exam.start", R"({"count":2})"));
        const auto completion = R"({"session":1,"responses":[{"selection":["ünicode"]},{"selection":["other"]}]})";
        auto result = call(db.get(), "exam.complete", completion);
        CHECK(result.at("correct") == 1 && result.at("wrong") == 1);
        CHECK(call(copy.get(), "exam.complete", completion).at("states") == result.at("states"));
        const auto history = call(db.get(), "attempt.history", "{}");
        const auto analytics = call(db.get(), "learning.analytics", "{}");
        CHECK(call(copy.get(), "learning.analytics", "{}") == analytics);
        call(db.get(), "question.import", R"([{"prompt":"insert"},{"prompt":"rollback","type":"bad"}])", HASU_INVALID);
        db.reset();
        integrity(path);
        db = open(path);
        CHECK(call(db.get(), "question.export", "{}") == bank);
        CHECK(call(db.get(), "attempt.history", "{}") == history);
        CHECK(call(db.get(), "exam.result", R"({"session":1})").at("result") == result);
        CHECK(call(db.get(), "learning.analytics", "{}") == analytics);
        db.reset();
        CHECK(std::filesystem::remove(path));
        std::cout << format << " passed with " << size << " records\n";
    }
}

void import_parity() {
    auto db = open(":memory:");
    const auto nested = R"({
        "text":"Bank heading","examName":"Practice","passage":"水 🌍",
        "questions":[{"domain":"Language","module":"Basics","questions":[
          {"uid":"same","questionText":"Pick","options":{"B":"blue","A":"red"},"answer":"A"},
          {"uid":"same","stem":"Pick","alternatives":["red","blue"],"correctIndex":0},
          {"questionBody":"Many","answerChoices":[{"id":"left","label":"one"},{"id":"right","label":"two"},
             {"label":"three"}],"correctAnswers":["left","right"]},
          {"statement":"Flag","answers":[{"text":"yes","isCorrect":true},{"text":"no"}]},
          {"prompt":"Ambiguous","choices":["same","same"],"correctAnswerText":"same"},
          {"prompt":"No key"}
        ]}]
    })";
    CHECK(call(db.get(), "question.preview", nested) == Json::parse(
        R"({"total":6,"eligible":4,"unresolved":2,"unresolvedIndices":[4,5]})"));
    call(db.get(), "question.preview", nested, HASU_CANCELLED, cancel_last);
    CHECK(call(db.get(), "question.list", "{}").empty());
    CHECK(call(db.get(), "question.import", nested).at("added") == 6);
    const auto lines = "\xef\xbb\xbf" R"({"prompt":"Truth","type":"true_false","answer":false}

{"prompt":"Value","type":"numeric","solution":"-3.5","tolerance":0.125}
{"prompt":"Manual","type":"essay","rubric":"Keep me"})";
    CHECK(call(db.get(), "question.preview", lines).at("eligible") == 3);
    CHECK(call(db.get(), "question.import", lines).at("added") == 3);
    const auto csv = "\xef\xbb\xbfPrompt,Type,Correct,Answer,Options,Notes\r\n"
                     "\"A, \"\"word\"\"\r\n🌿\",fill_in_the_blank,,ÄPFEL,, keep  \r\n"
                     "CSV,choice,[1],,\"[\"\"x\"\",\"\"y\"\"]\",last  ";
    CHECK(call(db.get(), "question.preview", csv).at("eligible") == 2);
    CHECK(call(db.get(), "question.import", csv).at("added") == 2);
    const auto exported = call(db.get(), "question.export", "{}");
    CHECK(exported.at("questions").at(9).at("Notes") == " keep  ");
    CHECK(exported.at("questions").at(10).at("Notes") == "last  ");
    // Keep dictionary insertion order in the wire representation.
    char *raw = nullptr;
    CHECK(hasu_call(db.get(), "question.export", "{}", nullptr, nullptr, &raw, nullptr) == HASU_OK);
    std::unique_ptr<char, decltype(&hasu_free)> wire(raw, &hasu_free);
    auto copy = open(":memory:");
    CHECK(call(copy.get(), "question.import", wire.get()).at("added") == 11);
    CHECK(call(copy.get(), "question.export", "{}") == exported);
    for (auto *workspace : {db.get(), copy.get()}) {
        CHECK(call(workspace, "concept.exact", "{}") == Json::parse("[[1,2]]"));
        call(workspace, "exam.start", R"({"count":10})", HASU_CONFLICT);
        auto exam = call(workspace, "exam.start", R"({"count":9})");
        const auto &items = exam.at("questions");
        CHECK(items.at(0).at("choices") == Json::array({"blue","red"}));
        CHECK(items.at(2).at("multiple") == true);
        CHECK(items.at(3).at("scenario") == "水 🌍" && items.at(3).at("section") == "Language");
        CHECK(items.at(7).at("prompt") == "A, \"word\"\r\n🌿");
        auto result = call(workspace, "exam.complete", R"({"session":1,"responses":[
            {"selection":[1],"confidence":"Certain"},{"selection":[0]},{"selection":[1,0]},
            {"selection":[0]},{"selection":[1]},{"selection":["-3.375"]},{"selection":["draft"]},
            {"selection":["　äpfel "]},{"selection":[0]}]})");
        CHECK(result.at("states") == Json::array({"correct","correct","correct","correct","correct",
                                                 "correct","pending","correct","wrong"}));
        CHECK(result.at("points") == 7 && result.at("maxPoints") == 8);
        auto analytics = call(workspace, "learning.analytics", "{}");
        CHECK(analytics.at("graded") == 8 && analytics.at("correct") == 7 && analytics.at("attemptedRows") == 8);
        CHECK(analytics.at("confidence").at("Certain").at("correct") == 1);
        call(workspace, "profile.save", R"({"format":"fancy.ai-exam-profile","schemaVersion":1,"id":"legacy",
          "count":4,"bankExam":"Practice","domainMode":"equal","types":["choice"],"marking":{"correct":2},
          "domains":[{"name":"Display","bankLabel":"Language","moduleMode":"equal",
                      "modules":[{"name":"Topic","bankLabel":"Basics"}]}]})");
        CHECK(call(workspace, "exam.start", R"({"profile":"legacy"})").at("questions").size() == 4);
    }
    for (const auto &input : {R"([{"prompt":"valid"},{"choices":[{"text":"not a question"}],"correct":0}])",
             R"({"prompt":"","options":[{"label":"x","text":"nested"}]})",
             "{\"prompt\":\"one\"}\n{\"prompt\":", "Prompt,Type\r\nOK,fill\r\n,choice",
             "Prompt,prompt\nA,B", "Prompt,Type\nOK,fill\n\"open,choice", "Prompt\n\xff"})
    {
        call(db.get(), "question.preview", input, HASU_INVALID);
        call(db.get(), "question.import", input, HASU_INVALID);
    }
    CHECK(call(db.get(), "question.export", "{}") == exported);
    auto longBank = open(":memory:");
    Json longRecord = {{"prompt",std::string(100000, 'q')},{"choices",{std::string(80000,'a'),"答"}},{"correct",1}};
    Json repeated = Json::array({longRecord,longRecord});
    CHECK(call(longBank.get(), "question.preview", repeated.dump()).at("eligible") == 2);
    call(longBank.get(), "question.import", repeated.dump());
    CHECK(call(longBank.get(), "question.export", "{}").at("questions") == repeated);
    Json unresolved = Json::array();
    for (int i = 0; i < 110; ++i) unresolved.push_back({{"prompt","Unresolved"}});
    auto preview = call(db.get(), "question.preview", unresolved.dump());
    CHECK(preview.at("unresolved") == 110 && preview.at("unresolvedIndices").size() == 100);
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

// Only installed during one hasu_open. Exercise SQLite failures after migration begins.
static bool interruptMigration;
static int faultCode;
int migration_fault(sqlite3 *db, char **, const sqlite3_api_routines *) {
    if (!interruptMigration)
        return sqlite3_exec(db, "PRAGMA max_page_count=1", nullptr, nullptr, nullptr);
    return sqlite3_set_authorizer(db, [](void *context, int action, const char *name,
                                         const char *, const char *, const char *) {
        if (action == SQLITE_CREATE_INDEX && name && std::string_view(name) == "question_topic")
            sqlite3_progress_handler(static_cast<sqlite3 *>(context), 1, [](void *) {
                faultCode = SQLITE_INTERRUPT;
                return 1;
            }, nullptr);
        return SQLITE_OK;
    }, db);
}

void storage(const std::string &path) {
    hasu_workspace *bad = nullptr;
    CHECK(hasu_open((path + "/missing/study.db").c_str(), &bad, nullptr) == HASU_STORAGE && !bad);
    auto db = open(path);
    call(db.get(), "question.import", R"([{"prompt":"P","type":"fill","answer":"a"},
                                         {"prompt":"Q","type":"fill","answer":"b"}])");
    call(db.get(), "exam.start", R"({"count":2})");
    call(db.get(), "exam.start", R"({"count":2})");
    call(db.get(), "exam.complete", R"({"session":1,"responses":[{},{}]})");
    call(db.get(), "concept.link", R"({"first":1,"second":999})", HASU_STORAGE);
    CHECK(call(db.get(), "concept.list", "{}").empty());
    sqlite3 *raw = nullptr;
    CHECK(sqlite3_open(path.c_str(), &raw) == SQLITE_OK);
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> lock(raw, sqlite3_close);
    CHECK(sqlite3_exec(raw, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) == SQLITE_OK);
    const auto submit = R"({"session":2,"responses":[{},{}]})";
    call(db.get(), "exam.complete", submit, HASU_STORAGE);
    CHECK(sqlite3_exec(raw, "ROLLBACK", nullptr, nullptr, nullptr) == SQLITE_OK);
    lock.reset();
    CHECK(call(db.get(), "exam.result", R"({"session":2})").at("completed") == false);
    sql(path, "UPDATE session SET completion_order=9223372036854775807 WHERE id=1");
    call(db.get(), "exam.complete", submit, HASU_STORAGE);
    sql(path, "UPDATE session SET completion_order=1 WHERE id=1;"
              "UPDATE session SET snapshot=json_set(snapshot,'$.rows[1]',1) WHERE id=2");
    call(db.get(), "exam.complete", submit, HASU_STORAGE);
    CHECK(call(db.get(), "attempt.history", "{}").size() == 1);
    sql(path, "UPDATE session SET snapshot=json_set(snapshot,'$.rows[1]',2) WHERE id=2;"
              "CREATE TRIGGER abort_submit AFTER UPDATE ON session BEGIN SELECT RAISE(ABORT,'test'); END;");
    call(db.get(), "exam.complete", submit, HASU_STORAGE);
    CHECK(call(db.get(), "exam.result", R"({"session":2})").at("completed") == false);
    sql(path, "DROP TRIGGER abort_submit");
    CHECK(call(db.get(), "exam.complete", submit).at("points") == 0);
    CHECK(call(db.get(), "attempt.history", "{}").size() == 2);
    db.reset();
    integrity(path);
    sql(path, "DROP INDEX session_completion_order");
    CHECK(hasu_open(path.c_str(), &bad, nullptr) == HASU_STORAGE && !bad);
    sql(path, "CREATE UNIQUE INDEX session_completion_order ON session(completion_order) WHERE completion_order IS NOT NULL;"
              "DROP TABLE review; CREATE TABLE review(question INTEGER PRIMARY KEY,payload TEXT NOT NULL);");
    CHECK(hasu_open(path.c_str(), &bad, nullptr) == HASU_STORAGE && !bad);
    std::filesystem::remove(path);
}

void protection(const std::string &path) {
    namespace fs = std::filesystem;
    auto utility = open(":memory:");
    auto directory = path + ".backup";
    auto request = Json{{"path",path},{"directory",directory}}.dump();
    auto inspect = [&](hasu_status status = HASU_OK) {
        return call(utility.get(), "workspace.inspect", request, status);
    };
    hasu_workspace *bad = nullptr;
    inspect(HASU_STORAGE);
    CHECK(!fs::exists(path));
    sql(path, "CREATE TABLE foreign_data(value);");
    inspect(HASU_CONFLICT);
    CHECK(hasu_open(path.c_str(), &bad, nullptr) == HASU_CONFLICT && !bad);
    sql(path, "PRAGMA application_id=123; PRAGMA user_version=2;");
    inspect(HASU_CONFLICT);
    sql(path, "PRAGMA application_id=1212240725;");
    inspect(HASU_STORAGE);
    sql(path, "PRAGMA user_version=9;");
    inspect(HASU_CONFLICT);
    fs::remove(path);
    for (int version : {1,2,3,4}) {
        auto db = open(path);
        call(db.get(), "question.import", R"({"exam":"Exam","questions":[
          {"uid":"same","id":41,"prompt":"Pick","choices":{"Z":"last","A":"first"},"answer":"Z","opaque":{"x":[true,null]}},
          {"uid":"same","prompt":"Bool","type":"truefalse","answer":true},
          {"prompt":"Fill","type":"fill","answer":"a"},{"prompt":"Manual","type":"essay"}]})");
        call(db.get(), "profile.save", R"({"id":"all","count":4,"marking":{"wrong":0.25}})");
        const auto exam = call(db.get(), "exam.start", R"({"profile":"all"})");
        CHECK(exam["questions"][0]["choices"] == Json::array({"last","first"}));
        call(db.get(), "exam.start", R"({"profile":"all"})");
        auto result = call(db.get(), "exam.complete", R"({"session":1,"responses":[
          {"selection":[0]},{"selection":[1]},{},{"selection":["review"]}]})");
        CHECK(result.at("states") == Json::array({"correct","wrong","blank","pending"}));
        call(db.get(), "review.record", R"({"row":2,"rating":"Good","now":100})");
        call(db.get(), "concept.link", R"({"first":1,"second":2})");
        if (version >= 3)
            call(db.get(), "question.revise", R"({"row":3,"revision":1,"question":{"prompt":"Changed","type":"fill","answer":"b"}})");
        if (version == 4) {
            call(db.get(), "study.save", R"({"id":"saved","rows":[3,2]})");
            call(db.get(), "question.delete", R"({"row":3,"revision":2})");
        }
        auto collect = [&](hasu_workspace *handle) {
            return Json::array({call(handle, "question.export", "{}"), call(handle, "profile.list", "{}"),
                call(handle, "exam.review", R"({"session":1})"), call(handle, "attempt.history", "{}"),
                call(handle, "review.due", R"({"now":86400100})"), call(handle, "concept.list", "{}"),
                call(handle, "question.revisions", R"({"row":3})"), call(handle, "study.list", "{}"),
                call(handle, "question.page", R"({"deleted":true})")});
        };
        auto before = collect(db.get());
        db.reset();
        if (version < 4)
            sql(path, "DROP INDEX active_questions; DROP INDEX review_due; DROP TABLE study_set;"
                      "ALTER TABLE question DROP COLUMN deleted; PRAGMA user_version=3;");
        if (version < 3)
            sql(path, "DROP TABLE archive; CREATE TABLE old(id INTEGER PRIMARY KEY,payload TEXT NOT NULL,"
                      "projection TEXT NOT NULL,context TEXT NOT NULL);"
                      "INSERT INTO old SELECT id,payload,projection,context FROM question; DROP TABLE question;"
                      "ALTER TABLE old RENAME TO question; PRAGMA user_version=2; VACUUM;");
        if (version == 1)
            sql(path, "DROP INDEX session_chronology; DROP INDEX session_completion_order;"
                      "ALTER TABLE session DROP COLUMN completion_order; PRAGMA user_version=1; VACUUM;");
        if (version == 2) {
            for (auto invalid : {"'broken'", "'{}'||char(0)||'trailing'", R"('{"prompt":"x","prompt":"y"}')", "'[]'"}) {
                sql(path, ("UPDATE question SET payload=" + std::string(invalid) + " WHERE id=4").c_str());
                CHECK(hasu_open(path.c_str(), &bad, nullptr) == HASU_STORAGE && !bad);
                CHECK(inspect().at("schema") == 2);
            }
            sql(path, R"(UPDATE question SET payload='{"prompt":"Manual","type":"essay"}' WHERE id=4)");
            for (bool interrupt : {false,true}) {
                interruptMigration = interrupt;
                faultCode = 0;
                auto hook = reinterpret_cast<void (*)()>(migration_fault);
                CHECK(sqlite3_auto_extension(hook) == SQLITE_OK);
                char *error = nullptr;
                auto status = hasu_open(path.c_str(), &bad, &error);
                std::unique_ptr<char, decltype(&hasu_free)> detail(error, &hasu_free);
                sqlite3_cancel_auto_extension(hook);
                CHECK(status == HASU_STORAGE && !bad);
                CHECK(inspect().at("schema") == 2);
                integrity(path);
                if (interrupt) CHECK(faultCode == SQLITE_INTERRUPT);
                else CHECK(error && std::string_view(error).find("full") != std::string_view::npos);
            }
        }
        auto info = inspect();
        CHECK(info.at("schema") == version && info.at("requiresMigration") == (version < 4));
        auto perms = fs::status(path).permissions();
        fs::permissions(path, fs::perms::owner_read);
        CHECK(inspect() == info);
        // Privileged test runners can still write despite the permission mask.
        if (!std::fstream(path, std::ios::in | std::ios::out))
            CHECK(hasu_open(path.c_str(), &bad, nullptr) == HASU_STORAGE && !bad);
        fs::permissions(path, perms);
        CHECK(inspect() == info);
        call(utility.get(), "workspace.backup", request, HASU_CANCELLED, cancel_last);
        CHECK(!fs::exists(directory));
        CHECK(call(utility.get(), "workspace.backup", request) == info);
        call(utility.get(), "workspace.backup", request, HASU_CONFLICT);
        CHECK(inspect() == info);
        auto backup = directory + "/workspace.sqlite";
        integrity(backup);
        auto restore = open(backup);
        CHECK(collect(restore.get()) == before);
        restore.reset();
        fs::remove_all(directory);
        std::barrier gate(2);
        std::atomic<int> opened = 0;
        auto concurrent = [&] {
            gate.arrive_and_wait();
            try {
                auto handle = open(path);
                if (collect(handle.get()) == before) ++opened;
            } catch (...) {}
        };
        std::jthread a(concurrent), b(concurrent);
        a.join();
        b.join();
        CHECK(opened == 2 && inspect().at("schema") == 4);
        db = open(path);
        CHECK(collect(db.get()) == before);
        auto completed = call(db.get(), "exam.complete", R"({"session":2,"responses":[
          {"selection":[0]},{"selection":[1]},{"selection":["a"]},{}]})");
        CHECK(completed.at("correct") == 2);
        if (version == 4)
            CHECK(call(db.get(), "study.get", R"({"id":"saved"})").at("rows") == Json::array({3,2}));
        db.reset();
        integrity(path);
        fs::remove(path);
    }
}

void resume_exam(const std::string &path) {
    auto db = open(path);
    call(db.get(), "question.import", R"([{"prompt":"Pick","section":"A","choices":["a","b"],"correct":1},
       {"prompt":"Also","section":"A","type":"truefalse","answer":false},
       {"prompt":"Numeric","type":"numerical","correct":1,"tolerance":0},
       {"prompt":"Manual","type":"descriptive","rubric":"private"}])");
    auto shortfall = call(db.get(), "exam.preview", R"({"count":4,"groups":[{"section":"A"},{"section":"A"}]})");
    CHECK(shortfall == Json::parse(R"({"available":false,"groups":[{"requested":2,"filled":2},{"requested":2,"filled":0}]})"));
    call(db.get(), "profile.save", R"({"id":"all","count":4,"marking":{"wrong":0.25}})");
    CHECK(call(db.get(), "exam.preview", R"({"profile":"all"})").at("available") == true);
    CHECK(call(db.get(), "exam.open", "{}").at("sessions").empty());
    auto started = call(db.get(), "exam.start", R"({"profile":"all"})");
    call(db.get(), "exam.practice", R"({"rows":[3,1]})");
    CHECK(call(db.get(), "exam.open", R"({"limit":1})").at("next") == 1);
    CHECK(call(db.get(), "exam.open", R"({"after":1})").at("sessions") == Json::array({2}));
    const auto session = R"({"session":1})";
    auto initial = call(db.get(), "exam.resume", session);
    CHECK(initial.at("revision") == 0 && initial.at("draft").is_null());
    CHECK(initial.at("questions") == started.at("questions"));
    CHECK(initial.dump().find("correct") == std::string::npos && initial.dump().find("private") == std::string::npos);
    call(db.get(), "exam.finish", R"({"session":1,"revision":0})", HASU_CONFLICT);
    Json save = Json::parse(R"({"session":1,"position":2,"revision":0,"elapsedMs":3500,
       "responses":[{"selection":[1]},{"skipped":true},{"selection":["1.0000001"]},{"selection":["essay"]}]})");
    for (auto invalid : {R"({"selection":[1,1]})",R"({"selection":[2]})",R"({"selection":[-1]})",
                         R"({"selection":[0],"skipped":true})",R"({"grade":"correct"})",R"({"checked":0})"}) {
        auto bad = save;
        bad["responses"][0] = Json::parse(invalid);
        call(db.get(), "exam.checkpoint", bad.dump(), HASU_INVALID);
    }
    call(db.get(), "exam.checkpoint", save.dump(), HASU_CANCELLED, cancel_last);
    CHECK(call(db.get(), "exam.resume", session) == initial);
    auto peer = open(path);
    CHECK(call(db.get(), "exam.checkpoint", save.dump()).at("revision") == 1);
    call(peer.get(), "exam.checkpoint", save.dump(), HASU_CONFLICT);
    call(peer.get(), "exam.finish", R"({"session":1,"revision":0})", HASU_CONFLICT);
    call(peer.get(), "question.delete", R"({"row":1,"revision":1})");
    call(peer.get(), "question.revise", R"({"row":3,"revision":1,"question":{"prompt":"New","type":"fill","correct":"1.0000001"}})");
    peer.reset();
    db.reset();
    db = open(path);
    auto resumed = call(db.get(), "exam.resume", session);
    CHECK(resumed.at("questions") == initial.at("questions"));
    CHECK(resumed["draft"]["responses"] == save["responses"] && resumed["draft"]["position"] == 2);
    save["revision"] = 1;
    save["elapsedMs"] = 3000;
    call(db.get(), "exam.checkpoint", save.dump(), HASU_INVALID);
    save["elapsedMs"] = 4000;
    CHECK(call(db.get(), "exam.checkpoint", save.dump()).at("revision") == 2);
    auto result = call(db.get(), "exam.finish", R"({"session":1,"revision":2})");
    CHECK(result.at("states") == Json::array({"correct","blank","wrong","pending"}));
    CHECK(result.at("points") == 0.75);
    CHECK(call(db.get(), "exam.review", session).at("responses") == save.at("responses"));
    call(db.get(), "exam.finish", R"({"session":1,"revision":2})", HASU_CONFLICT);
    call(db.get(), "exam.checkpoint", save.dump(), HASU_CONFLICT);
    call(db.get(), "exam.resume", session, HASU_CONFLICT);
    call(db.get(), "exam.resume", R"({"session":42})", HASU_NOT_FOUND);
    CHECK(call(db.get(), "exam.resume", R"({"session":2})")["questions"][0]["prompt"] == "Numeric");
    db.reset();
    std::filesystem::remove(path);
}

void browse_sets(const std::string &path) {
    auto handle = open(path);
    auto db = handle.get();
    auto peer = open(path);
    call(db, "question.import", R"({"exam":"Study","section":"Inherited","questions":[
       {"id":1,"uid":"u","prompt":"Straße%_!","choices":{"Z":"Ångström","A":"Other"},"answer":"Z","opaque":[false,4]},
       {"prompt":"STRASSE%_!","topic":"A","type":"fill","answer":"ok","explanation":"日本語 ÉCHO"},
       {"prompt":"StraßeXX","topic":"B","type":"essay"}]})");
    Json filter = {{"section","Inherited"},{"exam","Study"},{"search","strasse%_!"},{"limit",1}};
    auto first = call(db, "question.browse", filter.dump());
    CHECK(first.at("next") == 1 && first["items"][0]["row"] == 1);
    filter["after"] = first["next"];
    call(db, "question.browse", filter.dump(), HASU_INVALID);
    filter["token"] = first["token"];
    CHECK(call(db, "question.browse", filter.dump())["items"][0]["row"] == 2);
    call(peer.get(), "question.browse", filter.dump(), HASU_CONFLICT);
    CHECK(call(db, "question.browse", R"({"scope":"all","search":"ÅNG"})")["items"][0]["row"] == 1);
    CHECK(call(db, "question.browse", R"({"scope":"all","search":"écho","contains":true})")["items"][0]["row"] == 2);
    CHECK(call(db, "question.browse", R"({"topic":"B","type":"choice"})").at("items").empty());
    CHECK(call(db, "question.browse", "{}").at("items").size() == 3);
    auto facets = call(db, "question.facets", R"({"by":"topic","limit":1})");
    CHECK(facets["next"] == "" && facets["items"][0]["count"] == 1);
    auto more = Json{{"by","topic"},{"after",""},{"token",facets.at("token")}};
    CHECK(call(db, "question.facets", more.dump()).at("items").size() == 2);
    call(db, "question.facets", R"({"by":"xyz"})", HASU_INVALID);
    call(db, "question.facets", R"({"by":"topic"})", HASU_CANCELLED, cancel);
    auto patch = R"({"row":1,"revision":1,"fields":{"prompt":"Patched"}})";
    call(peer.get(), "question.patch", patch);
    call(db, "question.browse", filter.dump(), HASU_CONFLICT);
    call(db, "question.patch", patch, HASU_CONFLICT);
    call(db, "question.patch", R"({"row":1,"revision":2,"fields":{"uid":"lost"}})", HASU_INVALID);
    auto current = call(db, "question.browse", R"({"search":"patched"})").at("items").at(0);
    CHECK(current["context"]["section"] == "Inherited" && current["question"]["opaque"][1] == 4);
    auto exam = call(db, "exam.practice", R"({"rows":[1]})");
    CHECK(exam["questions"][0]["choices"] == Json::array({"Ångström","Other"}));
    const auto empty = R"({"id":"plan","rows":[]})";
    call(db, "study.create", empty);
    call(db, "study.create", empty, HASU_CONFLICT);
    auto draft = call(db, "study.read", empty);
    CHECK(draft["rows"].empty());
    draft["rows"] = {3,1};
    auto stale = call(peer.get(), "study.read", empty);
    call(db, "study.replace", draft.dump());
    call(db, "study.replace", draft.dump(), HASU_CONFLICT);
    call(peer.get(), "study.remove", stale.dump(), HASU_CONFLICT);
    CHECK(call(db, "study.read", empty).at("rows") == Json::array({3,1}));
    auto before = call(db, "question.facets", R"({"study":"plan","by":"section"})");
    CHECK(before["items"][0]["count"] == 2);
    call(db, "question.delete", R"({"row":3,"revision":1})");
    call(db, "question.facets", Json{{"by","section"},{"token",before["token"]}}.dump(), HASU_CONFLICT);
    CHECK(call(db, "question.facets", R"({"study":"plan","deleted":true,"by":"topic"})")["items"][0]["label"] == "B");
    auto remove = call(db, "study.read", empty);
    call(db, "study.remove", remove.dump());
    call(db, "study.read", empty, HASU_NOT_FOUND);
    CHECK(call(db, "question.page", "{}").at("items").size() == 2);
    peer.reset();
    handle.reset();
    std::filesystem::remove(path);
}

void evidence(const std::string &path) {
    auto handle = open(path);
    auto db = handle.get();
    call(db, "question.import", R"([{"prompt":"A","type":"truefalse","answer":true},
         {"prompt":"B","type":"fill","answer":"ok"},{"prompt":"C","type":"essay"},{"prompt":"No key"}])");
    auto empty = call(db, "learning.evidence", "{}");
    CHECK(empty.at("graded") == 0 && empty["coverage"]["active"] == 4 && empty["coverage"]["presented"] == 0);
    CHECK(call(db, "review.workload", R"({"now":0})").at("nextDue").is_null());
    for (int i = 0; i < 3; ++i) call(db, "exam.start", R"({"count":3})");
    call(db, "exam.complete", R"({"session":2,"responses":[{"selection":[1]},{},{"selection":["draft"]}]})");
    call(db, "exam.complete", R"({"session":1,"responses":[{"selection":[0]},{"selection":["ok"]},{}]})");
    call(db, "exam.complete", R"({"session":3,"responses":[{"selection":[0]},{},{}]})");
    call(db, "review.record", R"({"row":1,"rating":"Again","now":0})");
    call(db, "review.record", R"({"row":2,"rating":"Good","now":0})");
    CHECK(call(db, "review.workload", R"({"now":600000})") ==
          Json::parse(R"({"scheduled":2,"due":1,"nextDue":86400000})"));
    call(db, "question.delete", R"({"row":2,"revision":1})");
    handle.reset();
    // Equal timestamps then a backwards clock. First/latest use submission sequence.
    sql(path, "UPDATE session SET result=json_set(result,'$.completedAt',CASE id WHEN 3 THEN 50 ELSE 100 END)");
    handle = open(path);
    db = handle.get();
    auto totals = call(db, "learning.evidence", "{}");
    CHECK(totals == Json::parse(R"({"sessions":3,"correct":3,"wrong":1,"blank":4,"pending":1,
          "graded":4,"uniqueGraded":2,"firstCorrect":1,"latestCorrect":2,"repeatGrades":2,
          "coverage":{"active":3,"presented":2,"graded":1}})"));
    CHECK(call(db, "learning.evidence", R"({"from":50,"until":100})").at("sessions") == 1);
    CHECK(call(db, "learning.evidence", R"({"from":100})").at("firstCorrect") == 1);
    CHECK(call(db, "review.workload", R"({"now":600000})") ==
          Json::parse(R"({"scheduled":1,"due":1,"nextDue":null})"));
    call(db, "learning.evidence", "{}", HASU_CANCELLED, cancel);
    call(db, "learning.evidence", R"({"from":100,"until":99})", HASU_INVALID);
    call(db, "review.workload", R"({"now":0})", HASU_CANCELLED, cancel);
    handle.reset();
    std::filesystem::remove(path);
}

void seeded_draw(const std::string &path) {
    auto db = open(path);
    Json questions = Json::array();
    for (int i = 1; i <= 5; ++i)
        questions.push_back({{"prompt",std::to_string(i)},{"type","truefalse"},{"answer",true},
                             {"section",i % 2 ? "Odd" : "Even"}});
    call(db.get(), "question.import", questions.dump());
    const auto draw = R"({"seed":42,"settings":{"count":3}})";
    CHECK(call(db.get(), "exam.drawPreview", draw).at("available") == true);
    call(db.get(), "exam.draw", draw, HASU_CANCELLED, cancel);
    call(db.get(), "exam.draw", R"({"seed":18446744073709551615,"settings":{}})", HASU_INVALID);
    auto exam = call(db.get(), "exam.draw", draw);
    CHECK(exam.at("session") == 1);
    auto items = exam.at("questions");
    CHECK(items[0]["prompt"] == "2" && items[1]["prompt"] == "1" && items[2]["prompt"] == "5");
    call(db.get(), "exam.complete", R"({"session":1,"responses":[{},{"selection":[0]},{"selection":[1]}]})");
    db.reset();
    db = open(path);
    CHECK(call(db.get(), "exam.draw", draw).at("questions") == items);
    const auto unavailable = R"({"seed":42,"excludeSeen":true,"settings":{"count":3}})";
    CHECK(call(db.get(), "exam.drawPreview", unavailable).at("available") == false);
    call(db.get(), "exam.draw", unavailable, HASU_CONFLICT);
    auto remainder = call(db.get(), "exam.draw", R"({"seed":42,"excludeSeen":true,
        "settings":{"count":2,"groups":[{"section":"Odd"},{"section":"Even"}]}})");
    CHECK(remainder["questions"][0]["prompt"] == "3" && remainder["questions"][1]["prompt"] == "4");
    CHECK(call(db.get(), "exam.draw", R"({"seed":42,"settings":{"adaptive":true}})")["questions"][0]["prompt"] == "5");
    CHECK(call(db.get(), "exam.start", "{}")["questions"][0]["prompt"] == "1");
    db.reset();
    std::filesystem::remove(path);
}

void live_backup(const std::string &path) {
    auto db = open(path);
    db.reset();
    sql(path, "PRAGMA journal_mode=WAL;");
    db = open(path);
    call(db.get(), "question.import", R"({"prompt":"Before","type":"fill","answer":"yes"})");
    auto utility = open(":memory:");
    const auto directory = path + ".live";
    auto request = Json{{"path",path},{"directory",directory}}.dump();
    struct Writer {
        hasu_workspace *handle;
        bool committed = false;
    } state{db.get()};
    // Run a separate worker on a distinct handle after the read snapshot is pinned.
    auto advance = [](void *context, uint64_t done, uint64_t total) -> int32_t {
        if (done == 0 && total == 0) {
            auto &writer = *static_cast<Writer *>(context);
            std::jthread thread([&] {
                try {
                    call(writer.handle, "profile.save", R"({"id":"after"})");
                    writer.committed = true;
                } catch (...) {}
            });
        }
        return 0;
    };
    char *output = nullptr;
    auto status = hasu_call(utility.get(), "workspace.backup", request.c_str(), advance, &state, &output, nullptr);
    hasu_free(output);
    CHECK(status == HASU_OK && state.committed);
    auto restored = open(directory + "/workspace.sqlite");
    CHECK(call(restored.get(), "question.export", "{}") == call(db.get(), "question.export", "{}"));
    CHECK(call(restored.get(), "profile.list", "{}").empty());
    CHECK(call(db.get(), "profile.list", "{}").size() == 1);
    restored.reset();
    db.reset();
    std::filesystem::remove_all(directory);
    std::filesystem::remove(path);
}

void workflows(const std::string &path) {
    auto handle = open(path);
    auto db = handle.get();
    call(db, "question.import", R"({"section":"Science","questions":[
        {"uid":"A","prompt":"Cell%_!","type":"fill","correct":"old","extra":[1]},
        {"prompt":"Cell%_!","type":"fill","correct":"old"},
        {"prompt":"CellX"}]})");
    const auto filter = R"({"section":"Science","type":"fill","search":"cell%_!","limit":1})";
    auto page = call(db, "question.page", filter);
    CHECK(page.at("next") == 1 && page.at("items").size() == 1);
    CHECK(page["items"][0]["context"]["section"] == "Science");
    auto query = Json::parse(filter);
    query["after"] = page.at("next");
    page = call(db, "question.page", query.dump());
    CHECK(page.at("next").is_null() && page["items"][0]["row"] == 2);
    for (auto bad : {R"({"limit":0})", R"({"limit":1001})", R"({"after":0.1})", R"({"deleted":1})"})
        call(db, "question.page", bad, HASU_INVALID);
    call(db, "question.page", "{}", HASU_CANCELLED, cancel);
    call(db, "concept.link", R"({"first":1,"second":2})");
    CHECK(call(db, "concept.exact", "{}").size() == 1);
    call(db, "study.save", R"({"id":"set","rows":[2,1]})");
    call(db, "study.save", R"({"id":"set","rows":[1,1]})", HASU_INVALID);
    call(db, "study.save", R"({"id":"set","rows":[4]})", HASU_NOT_FOUND);
    call(db, "study.save", R"({"id":"set","rows":[2]})", HASU_CANCELLED, cancel);
    CHECK(call(db, "study.list", "{}") == Json::parse(R"([{"id":"set","count":2}])"));
    CHECK(call(db, "question.page", R"({"study":"set","search":"ell","contains":true})").at("items").size() == 2);
    auto set = call(db, "study.get", R"({"id":"set"})");
    CHECK(set.at("rows") == Json::array({2,1}));
    call(db, "exam.practice", R"({"rows":[3]})", HASU_CONFLICT);
    call(db, "exam.practice", R"({"rows":[1,1]})", HASU_INVALID);
    call(db, "exam.practice", R"({"rows":[1]})", HASU_CANCELLED, cancel);
    auto exam = call(db, "exam.practice", set.dump());
    CHECK(exam.at("session") == 1 && !exam["questions"][0].contains("correct"));
    const auto session = R"({"session":1})";
    call(db, "exam.review", session, HASU_CONFLICT);
    const auto edit = R"({"row":1,"revision":1,"question":{"uid":"A","prompt":"New","topic":"Changed","type":"fill","correct":"new","extra":[1]}})";
    call(db, "question.revise", R"({"row":1,"revision":1,"question":{"prompt":"Lost uid"}})", HASU_INVALID);
    call(db, "question.revise", edit, HASU_CANCELLED, cancel);
    CHECK(call(db, "question.revise", edit).at("revision") == 2);
    call(db, "question.revise", edit, HASU_CONFLICT);
    CHECK(call(db, "question.page", R"({"section":"Science","search":"New"})")["items"][0]["question"]["extra"][0] == 1);
    for (int row : {2,1})
        call(db, "review.record", Json{{"row",row},{"now",0},{"rating","Again"}}.dump());
    CHECK(call(db, "review.due", R"({"now":599999})").empty());
    auto queue = call(db, "review.due", R"({"now":600000,"limit":1})");
    CHECK(queue.size() == 1 && queue[0]["row"] == 1 && !queue[0]["question"].contains("correct"));
    call(db, "review.due", R"({"now":600000})", HASU_CANCELLED, cancel);
    call(db, "question.delete", R"({"row":1,"revision":1})", HASU_CONFLICT);
    CHECK(call(db, "question.delete", R"({"row":1,"revision":2})").at("revision") == 3);
    CHECK(call(db, "workspace.summary", "{}").at("questionCount") == 2);
    CHECK(call(db, "question.list", "{}").size() == 2);
    CHECK(call(db, "question.export", "{}").at("questions").size() == 2);
    CHECK(call(db, "concept.list", "{}").empty());
    CHECK(call(db, "review.due", R"({"now":600000})")[0]["row"] == 2);
    call(db, "review.record", R"({"row":1,"rating":"Good","now":1})", HASU_CONFLICT);
    call(db, "exam.practice", set.dump(), HASU_CONFLICT);
    call(db, "exam.start", R"({"count":2})", HASU_CONFLICT);
    auto result = call(db, "exam.complete", R"({"session":1,"responses":[{"selection":["old"]},{"selection":["old"]}]})");
    CHECK(result.at("correct") == 2);
    handle.reset();
    handle = open(path);
    db = handle.get();
    auto review = call(db, "exam.review", session);
    CHECK(review.at("rows") == set.at("rows") && review.at("result") == result);
    CHECK(review["questions"][1]["prompt"] == "Cell%_!");
    CHECK(call(db, "learning.analytics", "{}").at("correct") == 2);
    CHECK(call(db, "question.page", R"({"deleted":true})")["items"][0]["revision"] == 3);
    call(db, "question.restore", R"({"row":1,"revision":3})");
    CHECK(call(db, "question.revisions", R"({"row":1})").size() == 4);
    CHECK(call(db, "concept.list", "{}").size() == 1);
    CHECK(call(db, "review.due", R"({"now":600000})").size() == 2);
    CHECK(call(db, "exam.practice", set.dump())["questions"][1]["prompt"] == "New");
    call(db, "exam.complete", R"({"session":2,"responses":[{},{}]})");
    auto latest = call(db, "attempt.page", R"({"limit":1})");
    CHECK(latest["items"][0]["session"] == 2 && latest.at("next") == 2);
    auto earlier = call(db, "attempt.page", R"({"before":2})");
    CHECK(earlier.at("next").is_null() && earlier["items"][0]["result"] == result);
    auto bins = call(db, "learning.breakdown", R"({"by":"topic"})");
    CHECK(bins == Json::parse(R"([{"label":"","total":3,"graded":2,"correct":2},
                                  {"label":"Changed","total":1,"graded":0,"correct":0}])"));
    CHECK(call(db, "learning.breakdown", Json{{"by","section"},{"until",result.at("completedAt")}}.dump()).empty());
    call(db, "learning.breakdown", R"({"by":"topic","from":2,"until":2})", HASU_INVALID);
    call(db, "learning.breakdown", R"({"by":"exam"})", HASU_CANCELLED, cancel);
    call(db, "study.delete", R"({"id":"set"})");
    call(db, "study.get", R"({"id":"set"})", HASU_NOT_FOUND);
    handle.reset();
    // Recreate the development schema's revision storage before upgrading.
    sql(path, "DROP INDEX active_questions; DROP INDEX review_due; DROP TABLE study_set;"
              "ALTER TABLE question DROP COLUMN deleted; PRAGMA user_version=3;");
    handle = open(path);
    CHECK(call(handle.get(), "question.revisions", R"({"row":1})").size() == 4);
    CHECK(call(handle.get(), "exam.review", session) == review);
    handle.reset();
    integrity(path);
    std::filesystem::remove(path);
}

int main(int argc, char **argv) try {
    const auto token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path = (std::filesystem::temp_directory_path() /
                       ("hasu-hardening-" + std::to_string(token) + ".sqlite3")).string();
    struct Cleanup {
        std::string path;
        ~Cleanup() { std::error_code error; std::filesystem::remove(path, error); }
    } cleanup{path};
    if (argc == 2) {
        CHECK(std::string_view(argv[1]) == "--stress");
        stress_imports(path, 10000);
        return 0;
    }
    live_backup(path);
    seeded_draw(path);
    evidence(path);
    browse_sets(path);
    resume_exam(path);
    storage(path);
    protection(path);
    workflows(path);
    boundaries();
    import_parity();
    stress_imports(path, 250);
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

    const auto previousHistory = call(db.get(), "attempt.history", "{}");
    const auto previousResult = call(db.get(), "exam.result", R"({"session":2})");
    // Force the legacy tie path: schema 1 could only reconstruct an ID tie-break.
    db.reset();
    sql(path, "DROP INDEX active_questions; DROP INDEX review_due; DROP TABLE study_set;"
              "ALTER TABLE question DROP COLUMN deleted; DROP TABLE archive;"
              "ALTER TABLE question DROP COLUMN revision;");
    for (std::string field : {"exam", "section", "topic", "type", "prompt"})
        sql(path, ("DROP INDEX question_" + field + "; ALTER TABLE question DROP COLUMN " + field).c_str());
    sql(path, "PRAGMA user_version=2; CREATE TABLE study_set(dummy);");
    CHECK(hasu_open(path.c_str(), &invalid, nullptr) == HASU_STORAGE && !invalid);
    sql(path, "DROP TABLE study_set;");
    std::filesystem::copy_file(path, path + ".v2");
    {
        auto upgraded = open(path + ".v2");
        CHECK(call(upgraded.get(), "attempt.history", "{}") == previousHistory);
        CHECK(call(upgraded.get(), "question.export", "{}") == bank);
        CHECK(call(upgraded.get(), "question.page", "{}")["items"][0]["revision"] == 1);
    }
    std::filesystem::remove(path + ".v2");
    sql(path, "DROP INDEX session_chronology; DROP INDEX session_completion_order;"
              "ALTER TABLE session DROP COLUMN completion_order; PRAGMA user_version=1;");
    // Fail after ALTER TABLE. A retry must still see the unmodified legacy schema.
    sql(path, "CREATE INDEX session_chronology ON session(id)");
    CHECK(hasu_open(path.c_str(), &invalid, nullptr) == HASU_STORAGE && !invalid);
    sql(path, "DROP INDEX session_chronology");
    integrity(path);
    db = open(path);
    CHECK(call(db.get(), "question.export", "{}") == bank);
    CHECK(call(db.get(), "attempt.history", "{}").at(0).at("session") == 3);
    CHECK(call(db.get(), "workspace.summary", "{}").at("questionCount") == 2);

    auto migrated = call(db.get(), "attempt.history", "{}");
    // IDs 1 and 2 tied. Only the legacy tie-break order changes.
    CHECK(migrated == Json::array({previousHistory.at(0), previousHistory.at(2), previousHistory.at(1)}));
    db.reset();
    integrity(path);
    db = open(path);
    CHECK(call(db.get(), "attempt.history", "{}") == migrated);
    CHECK(call(db.get(), "exam.result", R"({"session":2})") == previousResult);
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
