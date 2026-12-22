#include "support.hpp"
#include <atomic>
#include <barrier>
#include <chrono>
#include <filesystem>
#include <random>
#include <thread>
#include <sqlite3.h>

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
    preservation();
    cancellation();
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
