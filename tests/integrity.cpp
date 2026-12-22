#include <set>
#include "support.hpp"
#include <atomic>
#include <barrier>
#include <chrono>
#include <filesystem>
#include <random>
#include <thread>
#include <sqlite3.h>

void allocation_parity() {
    auto db = open(":memory:");
    Json bank = Json::array();
    for (int i = 0; i < 36; ++i) {
        Json question = {{"prompt",std::to_string(i)},{"section",std::to_string(i % 3)},
                         {"topic",std::to_string(i % 4)},{"type","fill"}};
        if (i % 5) question["answer"] = "yes";
        bank.push_back(question);
    }
    call(db.get(), "question.import", bank.dump());
    std::mt19937 rng(20261222);
    int successful = 0, unavailable = 0;
    for (int trial = 0; trial < 128; ++trial) {
        Json groups = Json::array(), expected = Json::array(), allocation = Json::array();
        int total = 0;
        bool used[36] = {};
        int length = 1 + rng() % 6;
        for (int g = 0; g < length; ++g) {
            int quota = rng() % 6;
            if (g == 0 && !quota) quota = 1;
            total += quota;
            int section = static_cast<int>(rng() % 4) - 1;
            int topic = static_cast<int>(rng() % 5) - 1;
            Json group = {{"quota",quota}};
            if (section >= 0) group["section"] = std::to_string(section);
            if (topic >= 0) group["topic"] = std::to_string(topic);
            groups.push_back(group);
            // Independent group-major oracle. Zero-based i is the original prompt.
            int filled = 0;
            for (int i = 0; i < 36 && filled < quota; ++i) {
                if (used[i] || i % 5 == 0 || (section >= 0 && i % 3 != section) ||
                    (topic >= 0 && i % 4 != topic)) continue;
                expected.push_back(std::to_string(i));
                used[i] = true;
                ++filled;
            }
            allocation.push_back({{"requested",quota},{"filled",filled}});
        }
        auto input = Json{{"count",total},{"mode","manual"},{"groups",groups}}.dump();
        auto preview = call(db.get(), "exam.preview", input);
        CHECK(preview.at("groups") == allocation);
        bool enough = expected.size() == static_cast<size_t>(total);
        CHECK(preview.at("available") == enough);
        if (!enough) {
            call(db.get(), "exam.start", input, HASU_CONFLICT);
            ++unavailable;
            continue;
        }
        auto exam = call(db.get(), "exam.start", input);
        ++successful;
        CHECK(exam.at("session") == successful);
        CHECK(exam.at("questions").size() == expected.size());
        for (size_t i = 0; i < expected.size(); ++i)
            CHECK(exam["questions"][i]["prompt"] == expected.at(i));
    }
    CHECK(successful > 0 && unavailable > 0);
}

void queries() {
    auto db = open(":memory:");
    call(db.get(), "question.import", R"({"exam":"Exam","questions":[
      {"prompt":"%_! First","section":"A","topic":"shared"},
      {"prompt":"%_! Second","section":"A","topic":"shared","choices":["a","b"],"correct":0},
      {"prompt":"Third","section":"B","topic":"shared","type":"essay"},
      {"prompt":"Fourth","type":"numerical","answer":0}]})");
    auto request = Json::parse(R"({"exam":"Exam","section":"A","topic":"shared","type":"choice","eligible":true,
                                  "search":"%_!","limit":1})");
    auto page = call(db.get(), "question.browse", request.dump());
    CHECK(page.at("next").is_null() && page.at("items").at(0).at("row") == 2);
    request["eligible"] = false;
    CHECK(call(db.get(), "question.browse", request.dump())["items"][0]["row"] == 1);
    CHECK(call(db.get(), "question.facets", R"({"by":"topic","eligible":true})")["items"] ==
          Json::parse(R"([{"label":"","count":1},{"label":"shared","count":2}])"));
    call(db.get(), "question.browse", R"({"eligible":1})", HASU_INVALID);
    call(db.get(), "question.facets", R"({"by":"topic","eligible":"true"})", HASU_INVALID);
    CHECK(call(db.get(), "question.browse", R"({"search":""})")["items"].size() == 4);
    CHECK(call(db.get(), "question.page", R"({"after":9223372036854775807})")["items"].empty());
    for (auto op : {"question.page","question.browse"}) {
        CHECK(call(db.get(), op, Json{{"search",std::string(4096,'q')}}.dump())["items"].empty());
        call(db.get(), op, Json{{"search",std::string(4097,'q')}}.dump(), HASU_INVALID);
    }
    call(db.get(), "question.patch", R"({"row":1,"revision":1,"fields":{"type":"essay"}})");
    CHECK(call(db.get(), "question.browse", R"({"eligible":false})")["items"].empty());
    call(db.get(), "question.delete", R"({"row":1,"revision":2})");
    CHECK(call(db.get(), "question.browse", R"({"eligible":true,"deleted":true})")["items"][0]["row"] == 1);
    CHECK(call(db.get(), "exam.preview", R"({"count":4})")["available"] == false);
}

void grading_matrix() {
    auto db = open(":memory:");
    Json bank = Json::array();
    for (int i = 0; i < 120; ++i) {
        bank.push_back({{"prompt","Pick"},{"section",i % 2 ? "S" : "T"},{"topic","shared"},
                        {"choices",{"a","b","c"}},{"correct",i % 3}});
    }
    call(db.get(), "question.import", bank.dump());
    std::mt19937 random(71);
    int totalCorrect = 0, totalWrong = 0, totalBlank = 0;
    for (int trial = 0; trial < 12; ++trial) {
        auto exam = call(db.get(), "exam.start", R"({"count":120,"marking":{"correct":1,"wrong":1}})");
        Json responses = Json::array(), states = Json::array();
        int correct = 0, wrong = 0, blanks = 0;
        for (int i = 0; i < 120; ++i) {
            int mode = trial < 3 ? trial : trial == 3 ? i % 2 : random() % 3;
            if (mode == 2) {
                responses.push_back(Json::object());
                states.push_back("blank");
                ++blanks;
            } else {
                responses.push_back({{"selection",{(i + mode) % 3}}});
                states.push_back(mode ? "wrong" : "correct");
                if (mode) ++wrong;
                else ++correct;
            }
        }
        auto request = Json{{"session",exam.at("session")},{"responses",responses}}.dump();
        auto score = call(db.get(), "exam.complete", request);
        CHECK(score.at("states") == states && score.at("points") == correct - wrong);
        CHECK(score.at("maxPoints") == 120 && score.at("penalty") == wrong && score.at("blank") == blanks);
        CHECK(score["sections"][0]["total"] == 60 && score["sections"][1]["total"] == 60);
        call(db.get(), "exam.complete", request, HASU_CONFLICT);
        totalCorrect += correct;
        totalWrong += wrong;
        totalBlank += blanks;
    }
    call(db.get(), "exam.start", "{}");
    auto stats = call(db.get(), "learning.evidence", "{}");
    CHECK(stats.at("sessions") == 12 && stats.at("uniqueGraded") == 120);
    CHECK(stats.at("correct") == totalCorrect && stats.at("wrong") == totalWrong && stats.at("blank") == totalBlank);
    auto topics = call(db.get(), "learning.breakdown", R"({"by":"topic"})");
    CHECK(topics.size() == 1 && topics[0]["total"] == 1440 && topics[0]["graded"] == 1440 - totalBlank);

    auto partial = open(":memory:");
    call(partial.get(), "question.import", R"({"prompt":"Several","choices":["a","b","c","d"],"correct":[0,2],"maxMarks":4})");
    for (int mask = 0; mask < 16; ++mask) {
        auto exam = call(partial.get(), "exam.start", R"({"marking":{"profileScoring":true,"partial":true,"selectionPenalty":0.5}})");
        Json selection = Json::array();
        for (int i = 3; i >= 0; --i) if (mask & (1 << i)) selection.push_back(i);
        int hits = (mask & 1) + ((mask >> 2) & 1);
        int misses = ((mask >> 1) & 1) + ((mask >> 3) & 1);
        auto request = Json{{"session",exam.at("session")},{"responses",{{{"selection",selection}}}}}.dump();
        auto result = call(partial.get(), "exam.complete", request);
        CHECK(result["points"] == std::max(0., 2. * hits - 0.5 * misses));
        CHECK(result["states"][0] == (mask == 5 ? "correct" : mask ? "wrong" : "blank"));
    }
}

void mutations() {
    auto started = std::chrono::steady_clock::now();
    std::mt19937 random(30271);
    const std::string seeds[] = {
        R"({"prompt":"Q","choices":["α","β"],"correct":0})",
        R"({"section":"S","questions":[{"prompt":"N","type":"numeric","answer":12}]})",
        "{\"prompt\":\"x\"}\n{\"prompt\":\"y\"}",
        "prompt,type,answer\r\n\"a,b\",fill,word\r\n",
        R"({"prompt":"Q","opaque":{"a":[true,null,"x"]}})"
    };
    auto db = open(":memory:");
    int accepted = 0;
    for (int i = 0; i < 1000; ++i) {
        auto input = seeds[i % 5];
        int edits = 1 + random() % 4;
        while (edits-- && !input.empty()) {
            auto offset = random() % input.size();
            char value = static_cast<char>(1 + random() % 255);
            switch (random() % 3) {
            case 0: input.erase(offset,1); break;
            case 1: input[offset] = value; break;
            default: input.insert(offset,1,value);
            }
        }
        char *output = nullptr, *error = nullptr;
        auto status = hasu_call(db.get(), "question.preview", input.c_str(), nullptr, nullptr, &output, &error);
        std::unique_ptr<char, decltype(&hasu_free)> response(output, hasu_free), detail(error, hasu_free);
        CHECK(status == HASU_OK || status == HASU_INVALID);
        if (status == HASU_INVALID) {
            CHECK(!output && error);
            call(db.get(), "question.import", input, HASU_INVALID);
        } else {
            CHECK(output && !error);
            auto preview = Json::parse(output);
            CHECK(call(db.get(), "question.import", input).at("added") == preview.at("total"));
            auto bank = call(db.get(), "question.export", "{}");
            CHECK(bank.at("questions").size() == preview.at("total"));
            auto copy = open(":memory:");
            call(copy.get(), "question.import", bank.dump());
            CHECK(call(copy.get(), "question.export", "{}") == bank);
            ++accepted;
            db = open(":memory:");
        }
        CHECK(call(db.get(), "question.list", "{}").empty());
    }
    CHECK(accepted > 0 && accepted < 1000);
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    std::cout << "1000 mutations, " << accepted << " accepted in " << duration.count() << " ms\n";
}

void projections() {
    auto db = open(":memory:");
    Json bad = Json::parse(R"([
      {"choices":[{"text":"x","isCorrect":true},"y"],"correctIndex":40},
      {"choices":["x","y"],"correctIndex":42,"answer":"B"},
      {"choices":["x","y"],"answer":"A,"},
      {"choices":["x","y"],"answer":"A and"},
      {"choices":["x","y"],"answer":"A;;B"},
      {"choices":[{"id":"k","text":"1"},{"id":"k","text":"2"}],"answer":"k"},
      {"choices":["same","same"],"correctAnswerText":"same"},
      {"choices":["-1","y"],"correctIndex":-1},
      {"choices":["x","y"],"answer":[0,null]},
      {"type":"fill","answer":"　"},
      {"type":"fill","answer":["valid",{"bad":1}]},
      {"type":"numerical","correct":1,"tolerance":"oops"}
    ])");
    for (auto &record : bad) record["prompt"] = "Repair";
    auto stats = call(db.get(), "question.preview", bad.dump());
    CHECK(stats.at("eligible") == 0 && stats.at("unresolved") == bad.size());
    CHECK(call(db.get(), "question.import", bad.dump()).at("added") == bad.size());
    CHECK(call(db.get(), "question.export", "{}").at("questions") == bad);
    call(db.get(), "exam.start", "{}", HASU_CONFLICT);
    call(db.get(), "exam.practice", R"({"rows":[1]})", HASU_CONFLICT);
    call(db.get(), "question.patch", R"({"row":1,"revision":1,"fields":{"correctIndex":1}})");
    call(db.get(), "question.import", R"([
       {"prompt":"Two","choices":["alpha","beta","gamma"],"answer":"A AND C"},
       {"prompt":"Literal","choices":["a and b","other"],"correctAnswerText":"a and b"},
       {"prompt":"Sparse","choices":["x","y"],"correctIndex":"","answer":"A"}])");
    call(db.get(), "exam.start", R"({"count":4})");
    CHECK(call(db.get(), "exam.complete", R"({"session":1,"responses":[
         {"selection":[1]},{"selection":[2,0]},{"selection":[0]},{"selection":[0]}]})").at("correct") == 4);
}

void preservation() {
    auto db = open(":memory:");
    for (auto input : {R"({"prompt":"Q","uid":18446744073709551616})",
                       R"({"prompt":"Q","opaque":[-9223372036854775809]})",
                       "{\"prompt\":\"A\"}\n{\"prompt\":\"B\",\"id\":99999999999999999999}"})
        call(db.get(), "question.import", input, HASU_INVALID);
    CHECK(call(db.get(), "question.list", "{}").empty());
    auto source = R"({"questions":[{"prompt":"escaped \" and \\","uid":18446744073709551615,
        "min":-9223372036854775808,"float":1e27,"metadata":{"opaque":[null,false,"🌱\n"]},
        "answer":"18446744073709551616","type":"fill"}]})";
    call(db.get(), "question.import", source);
    auto output = call(db.get(), "question.export", "{}");
    CHECK(output == Json::parse(source));
    CHECK(output["questions"][0]["uid"].is_number_unsigned());
    call(db.get(), "exam.start", "{}");
    CHECK(call(db.get(), "exam.complete", R"({"session":1,"responses":[{"selection":["18446744073709551616"]}]})").at("correct") == 1);
    char *raw = nullptr, *error = nullptr;
    CHECK(hasu_call(db.get(), "question.page", R"({"search":"private-record)", nullptr, nullptr, &raw, &error) == HASU_INVALID);
    CHECK(!raw && error && std::string_view(error).find("private-record") == std::string_view::npos);
    hasu_free(error);
}

struct Poll {
    int stop, calls = 0;
    bool invalid = false;
    std::thread::id owner = std::this_thread::get_id();
    static int32_t check(void *context, uint64_t done, uint64_t total) {
        auto &state = *static_cast<Poll *>(context);
        state.invalid |= (total && done > total) || state.owner != std::this_thread::get_id();
        return ++state.calls >= state.stop;
    }
};

void cancellation() {
    Json bank = Json::array();
    std::string csv = "prompt,answer,type\r\n", lines;
    for (int i = 0; i < 600; ++i) {
        bank.push_back({{"prompt","Question"},{"answer","ok"},{"type","fill"}});
        csv += "Question,ok,fill\r\n";
        lines += bank.back().dump() + "\n";
    }
    auto db = open(":memory:");
    for (const auto &input : {bank.dump(),csv,lines}) {
        for (int stop : {1,2,3}) {
            Poll state{stop};
            char *raw = nullptr;
            CHECK(hasu_call(db.get(), "question.import", input.c_str(), Poll::check, &state, &raw, nullptr) == HASU_CANCELLED);
            CHECK(!raw && state.calls == stop && !state.invalid);
            CHECK(call(db.get(), "question.list", "{}").empty());
        }
    }
    // A caller may signal shutdown from another thread. The owner waits for
    // hasu_call to return before closing the handle and releasing the context.
    struct Shutdown {
        std::barrier<> gate{2};
        std::atomic<bool> stop = false;
        std::atomic<int> notifications = 0;
    } shutdown;
    std::jthread worker([&] {
        auto cb = [](void *ctx, uint64_t done, uint64_t total) -> int32_t {
            auto &state = *static_cast<Shutdown *>(ctx);
            if (total && done == 5) {
                state.gate.arrive_and_wait();
                state.stop.wait(false);
            }
            if (state.stop) ++state.notifications;
            return state.stop;
        };
        char *output = nullptr;
        auto status = hasu_call(db.get(), "question.import", lines.c_str(), cb, &shutdown, &output, nullptr);
        if (!shutdown.stop) shutdown.gate.arrive_and_drop();
        if (status != HASU_CANCELLED || output) shutdown.notifications = -1;
        hasu_free(output);
    });
    shutdown.gate.arrive_and_wait();
    shutdown.stop = true;
    shutdown.stop.notify_all();
    worker.join();
    CHECK(shutdown.notifications == 1 && call(db.get(), "question.list", "{}").empty());
    db.reset();
    for (int i = 0; i < 32; ++i) {
        auto scratch = open(":memory:");
        CHECK(call(scratch.get(), "question.export", "{}").at("questions").empty());
    }
}

void summaries() {
    auto db = open(":memory:");
    auto caps = call(db.get(),"kernel.capabilities","{}").at("features");
    CHECK(caps.at("question.summaries") == 1 && caps.at("question.detail") == 1);
    CHECK(call(db.get(),"question.summaries","{}").at("items").empty());
    Json source = {{"prompt",std::string(159,'a')+"🌱"},{"type","fill"},{"answer","secret"},
                   {"metadata",std::string(8192,'x')}};
    Json bank = Json::array();
    for (int i=0;i<100;++i) bank.push_back(source);
    call(db.get(),"question.import",bank.dump());
    auto full = call(db.get(),"question.browse","{}").dump().size();
    auto compact = call(db.get(),"question.summaries","{}").dump();
    CHECK(compact.size()*10 < full && compact.find("secret") == std::string::npos);
    std::cout << "100 rows full/summary bytes " << full << "/" << compact.size() << '\n';
    Json query = {{"eligible",true},{"limit",1}};
    for (int i=1;i<=100;++i) {
        auto page = call(db.get(),"question.summaries",query.dump());
        auto row = page.at("items").at(0);
        CHECK(row.at("row") == i && row.at("preview") == std::string(159,'a'));
        CHECK(row.at("truncated") && row.at("promptBytes") == 163);
        CHECK(page.at("next").is_null() == (i == 100));
        query["after"] = page.at("next");
        query["token"] = page.at("token");
        if (i == 1) {
            auto changed = query;
            changed["eligible"] = false;
            call(db.get(),"question.summaries",changed.dump(),HASU_CONFLICT);
            changed = query;
            changed["after"] = 2;
            call(db.get(),"question.summaries",changed.dump(),HASU_CONFLICT);
        }
    }
    auto first = call(db.get(),"question.summaries",R"({"limit":1})");
    call(db.get(),"question.delete",R"({"row":1,"revision":1})");
    call(db.get(),"question.summaries",Json{{"token",first.at("token")},{"after",1}}.dump(),HASU_CONFLICT);
    auto detail = call(db.get(),"question.detail",R"({"row":1})");
    CHECK(detail.at("deleted") && detail.at("revision") == 2 && detail.at("question") == source);
    call(db.get(),"question.detail",R"({"row":101})",HASU_NOT_FOUND);
}

void diagnostics() {
    auto db = open(":memory:");
    auto inspect = [&](const std::string &data) { return call(db.get(),"question.inspectImport",data); };
    CHECK(inspect(R"({"prompt":"P","prompt":"Q"})").at("errors") == 1);
    CHECK(inspect("prompt,type,answer\r\nP,fill,x\r\n").at("format") == "csv");
    CHECK(inspect("{\"prompt\":\"a\"}\n{\"prompt\":\"b\"}").at("format") == "jsonl");
    auto result = inspect(R"([{"prompt":"private","id":1,"type":"fill","answer":"secret"},
        {"prompt":"private","id":1,"type":"fill","answer":"secret"},
        {"prompt":"Q","type":"bogus"},{"prompt":"N","type":"numerical","tolerance":-1}])");
    CHECK(result.at("errors") == 2 && result.at("eligible") == 2 && result.at("total") == 4);
    for (auto code : {"duplicateId","duplicateProjection","unsupportedType","invalidTolerance"})
        CHECK(result.dump().find(code) != std::string::npos);
    CHECK(result.dump().find("private") == std::string::npos && result.dump().find("secret") == std::string::npos);
    auto warnings = inspect(R"({"prompt":"Q","options":[{"id":"a","text":"1"},{"id":"a","text":"2"}],
        "answer":"a","solution":"2","max_marks":"bad"})").dump();
    for (auto code : {"duplicateOptionId","multipleAnswerFields","ambiguousAnswer","invalidMarking"})
        CHECK(warnings.find(code) != std::string::npos);
    Json many = Json::array();
    for (int i=0;i<200;++i) many.push_back({{"prompt","Q"}});
    auto capped = inspect(many.dump());
    CHECK(capped.at("truncated") && capped.at("diagnostics").size() == 100 && capped.at("diagnosticCount") > 100);
    CHECK(call(db.get(),"workspace.summary","{}").at("questionCount") == 0);
}

void bulk_edits() {
    auto db = open(":memory:");
    Json bank = Json::array(), rows = Json::array();
    for (int i=1;i<=1000;++i) {
        bank.push_back({{"prompt","P"},{"id",i},{"extra",true},{"section","A"}});
        rows.push_back({{"row",i},{"revision",1}});
    }
    call(db.get(),"question.import",bank.dump());
    Json edit = {{"action","patch"},{"fields",{{"section","B"}}},{"rows",rows}};
    auto unchanged = [&] {
        auto listed = call(db.get(),"question.list","{}");
        CHECK(listed.size() == bank.size());
        for (size_t i=0;i<bank.size();++i) CHECK(listed.at(i).at("question") == bank.at(i));
    };
    for (int stale : {0,499,999}) {
        auto bad = edit;
        bad["rows"][stale]["revision"] = 2;
        CHECK(call(db.get(),"question.bulkPreview",bad.dump()).at("conflicts") == 1);
        call(db.get(),"question.bulkApply",bad.dump(),HASU_CONFLICT);
        unchanged();
    }
    CHECK(call(db.get(),"question.bulkPreview",edit.dump()).at("affected") == 1000);
    unchanged();
    call(db.get(),"question.bulkApply",edit.dump(),HASU_CANCELLED,
        [](void *,uint64_t n,uint64_t total)->int32_t { return n == total && total; });
    unchanged();
    auto undo = call(db.get(),"question.bulkApply",edit.dump()).at("undo");
    auto stale = undo;
    stale["rows"][999]["revision"] = 1;
    call(db.get(),"question.bulkUndo",stale.dump(),HASU_CONFLICT);
    CHECK(call(db.get(),"question.detail",R"({"row":1})").at("question").at("section") == "B");
    call(db.get(),"question.bulkUndo",undo.dump());
    unchanged();
    call(db.get(),"question.bulkUndo",undo.dump(),HASU_CONFLICT);
    CHECK(call(db.get(),"question.revisions",R"({"row":1})").size() == 3);
    auto hide = call(db.get(),"question.bulkApply",R"({"action":"delete","rows":[{"row":1,"revision":3}]})");
    call(db.get(),"question.bulkUndo",hide.at("undo").dump());
    unchanged();
}

void maximum_matching() {
    auto db = open(":memory:");
    Json bank = Json::array();
    for (int i=0;i<4;++i)
        bank.push_back({{"prompt",std::to_string(i)},{"type","fill"},{"answer","hidden"},
                        {"section",i<2?"A":"B"},{"topic",i%2?"Y":"X"}});
    call(db.get(),"question.import",bank.dump());
    call(db.get(),"exam.maximumPreview",R"({"settings":{},"excludeSeen":true})",HASU_INVALID);
    for (int a=1;a<=4;++a) for (int b=0;b<=3;++b) for (int c=0;c<=3;++c) {
        Json groups = {{{"quota",a}},{{"quota",b},{"section","A"}},{{"quota",c},{"topic","X"}}};
        Json settings = {{"count",a+b+c},{"mode","manual"},{"groups",groups}};
        if (a==2 && b==2 && !c) CHECK(!call(db.get(),"exam.preview",settings.dump()).at("available"));
        Json input = {{"settings",settings}};
        int best = 0;
        // Two bits per row encode unused, unrestricted, A or X.
        for (int mask=0;mask<256;++mask) {
            int n[4] = {};
            bool valid = true;
            for (int i=0;i<4;++i) {
                int g = (mask >> (2*i)) & 3;
                if ((g==2 && i>=2) || (g==3 && i%2)) valid = false;
                ++n[g];
            }
            if (valid && n[1]<=a && n[2]<=b && n[3]<=c) best = std::max(best,4-n[0]);
        }
        auto report = call(db.get(),"exam.maximumPreview",input.dump());
        CHECK(report.at("maximum") == best && report.at("shortfall") == a+b+c-best);
        if (best < a+b+c) {
            call(db.get(),"exam.maximum",input.dump(),HASU_CONFLICT);
            continue;
        }
        for (int pass=0;pass<2;++pass) {
            if (pass) input["seed"] = 123;
            auto questions = call(db.get(),"exam.maximum",input.dump()).at("questions");
            CHECK(questions == call(db.get(),"exam.maximum",input.dump()).at("questions"));
            CHECK(questions.dump().find("hidden") == std::string::npos);
            std::set<std::string> used;
            for (int i=0;i<best;++i) {
                CHECK(used.insert(questions.at(i).at("prompt").get<std::string>()).second);
                if (i>=a && i<a+b) CHECK(questions.at(i).at("section")=="A");
                if (i>=a+b) CHECK(questions.at(i).at("topic")=="X");
            }
        }
    }
}

void hierarchy_evidence() {
    auto db = open(":memory:");
    auto report = [&] { return call(db.get(),"learning.hierarchy",R"({"now":0})"); };
    CHECK(report().at("total").at("accuracy").is_null());
    call(db.get(),"question.import",R"([{"prompt":"1","type":"fill","answer":"x","section":"A","topic":"T"},
        {"prompt":"2","type":"fill","answer":"x","section":"B","topic":"T"}])");
    auto answer = [&](const char *section,const char *value) {
        auto exam = call(db.get(),"exam.start",Json{{"section",section}}.dump());
        Json responses = Json::array({Json{{"selection",Json::array({value})}}});
        call(db.get(),"exam.complete",Json{{"session",exam.at("session")},{"responses",responses}}.dump());
    };
    for (int i=0;i<10;++i) answer("A","x");
    answer("B","wrong");
    auto result = report();
    auto total = result.at("total");
    CHECK(total.at("sessions")==11 && total.at("presentations")==11);
    CHECK(total.at("accuracy")==10.0/11 && total.at("latestAccuracy")==0.5);
    CHECK(total.at("firstAccuracy")==0.5 && total.at("repeatGrades")==9);
    CHECK(result.at("groups").size()==2);
    answer("A","wrong");
    answer("B","x");
    call(db.get(),"question.patch",R"({"row":1,"revision":1,"fields":{"topic":"U"}})");
    result = report();
    CHECK(result.at("total").at("improved")==1 && result.at("total").at("declined")==1);
    CHECK(result.at("groups").size()==3);
    auto old = result.at("groups").at(0).at("evidence");
    CHECK(old.at("graded")==11 && old.at("current").at("active")==0);
    CHECK(call(db.get(),"learning.hierarchy",R"({"now":0,"until":1})").at("total").at("graded")==0);
}

void discovery() {
    auto db = open(":memory:");
    auto caps = call(db.get(), "kernel.capabilities", "{}");
    CHECK(caps.at("abi") == hasu_abi_version() && caps.at("release") == hasu_version());
    CHECK(caps.at("schema") == 4 && caps.at("features").at("question.browse") == 1);
    CHECK(call(db.get(), "question.browse", "{}").at("items").empty());
    call(db.get(), "question.browse", R"({"limit":1001})", HASU_INVALID);
    call(db.get(), "exam.draw", R"({"settings":{},"seed":0})", HASU_CONFLICT);
    call(db.get(), "kernel.capabilities", "[]", HASU_INVALID);
}

int main() try {
    discovery();
    hierarchy_evidence();
    maximum_matching();
    bulk_edits();
    diagnostics();
    summaries();
    allocation_parity();
    queries();
    grading_matrix();
    mutations();
    projections();
    preservation();
    cancellation();
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
