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

int main() try {
    allocation_parity();
    queries();
    projections();
    preservation();
    cancellation();
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
