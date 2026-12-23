// Optional standalone corpus. See VERIFICATION.md for sanitized invocation.
#include "support.hpp"
#include <chrono>
#include <random>

int main() try {
    const std::pair<const char *,const char *> corpus[] = {
        {"question.inspectImport", R"({"questions":[{"prompt":"P","options":["X","X"],"answer":"X"}]})"},
        {"question.inspectImport", "prompt,type,answer\r\nP,fill,X\r\n"},
        {"question.inspectImport", "{\"prompt\":\"P\"}\n{\"prompt\":\"Q\"}"},
        {"question.summaries", R"({"search":"%_","limit":2,"scope":"all"})"},
        {"question.summaries", R"({"after":1,"token":"stale"})"},
        {"question.bulkPreview", R"({"action":"patch","fields":{"topic":"T"},"rows":[{"row":1,"revision":1}]})"},
        {"question.bulkApply", R"({"action":"delete","rows":[{"row":1,"revision":0}]})"},
        {"question.bulkUndo", R"({"action":"previous","rows":[{"row":1,"revision":0}]})"},
        {"exam.maximumPreview", R"({"settings":{"count":1,"groups":[{"section":"A"}]},"seed":23})"},
        {"learning.hierarchy", R"({"now":0,"by":"type"})"},
        {"learning.plan", R"({"now":0,"limit":10,"policy":"adaptive-v2"})"},
        {"learning.recommend", R"({"now":0,"minimum":1})"},
        {"learning.compare", R"({"before":{"from":0,"until":1},"after":{"from":1,"until":2}})"},
        {"question.query", R"({"scope":"all","section":["A"],"sort":"recent","search":"%"})"},
        {"question.duplicates", R"({"category":"conflict","limit":1})"},
        {"question.similar", R"({"row":1,"percent":50})"},
        {"blueprint.bounded", R"({"groups":[{"min":1},{"max":3}],"total":4})"},
        {"exam.complete", R"({"session":1,"responses":[{"selection":["1e309"]}]})"},
        {"review.schedule", R"({"now":0,"rating":"Good","previous":{"ease":2.5,"interval":99}})"},
        {"study.edit", R"({"id":"s","token":"stale","action":"remove","rows":[1]})"}
    };
    auto db = open(":memory:");
    call(db.get(),"question.import",R"({"prompt":"P","type":"fill","answer":"X","section":"A"})");
    call(db.get(),"question.import",R"({"prompt":"N","type":"numerical","answer":1})");
    call(db.get(),"exam.practice",R"({"rows":[2]})");
    std::mt19937 rng(9461);
    auto start = std::chrono::steady_clock::now();
    int ok = 0;
    for (int i=0;i<10000;++i) {
        auto [name,seed] = corpus[i % std::size(corpus)];
        std::string wire(seed);
        for (int edits=1+rng()%4; edits>0 && !wire.empty(); --edits) {
            size_t pos = rng()%wire.size();
            char byte = static_cast<char>(1+rng()%255);
            switch (rng()%3) {
            case 0: wire.erase(pos,1); break;
            case 1: wire[pos] = byte; break;
            default: wire.insert(pos,1,byte);
            }
        }
        char *output = nullptr, *error = nullptr;
        auto status = hasu_call(db.get(),name,wire.c_str(),nullptr,nullptr,&output,&error);
        std::unique_ptr<char,decltype(&hasu_free)> result(output,hasu_free), failure(error,hasu_free);
        if (status == HASU_OK) {
            CHECK(output && !error && Json::accept(output));
            ++ok;
        } else {
            CHECK(!output && error);
            CHECK(status == HASU_INVALID || status == HASU_CONFLICT || status == HASU_NOT_FOUND);
        }
    }
    auto elapsed = std::chrono::steady_clock::now()-start;
    std::cout << "seed 9461, 10000 requests, " << ok << " OK including diagnostic reports, "
              << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() << " ms\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
