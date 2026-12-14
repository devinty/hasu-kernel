#include "hasu_kernel.h"
#include <nlohmann/json.hpp>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>

using Json = nlohmann::ordered_json;
using Clock = std::chrono::steady_clock;

double measure(hasu_workspace *db, const char *operation, const char *input) {
    char *output = nullptr;
    const auto start = Clock::now();
    auto status = hasu_call(db, operation, input, nullptr, nullptr, &output, nullptr);
    auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    hasu_free(output);
    if (status != HASU_OK)
        throw std::runtime_error(operation);
    return elapsed;
}

int main(int argc, char **argv) {
    if (argc != 3)
        return 1;
    const int count = std::stoi(argv[1]);
    const std::filesystem::path path(argv[2]);
    if (std::filesystem::exists(path) || count <= 0)
        return 2;
    Json bank = Json::array();
    for (int i = 0; i < count; ++i)
        bank.push_back({{"uid", i}, {"prompt", "Benchmark record " + std::to_string(i)},
                        {"choices", {"First", "Second", "Third", "Fourth"}}, {"correct", {i % 4}},
                        {"section", "Section " + std::to_string(i % 10)}, {"topic", "Topic"},
                        {"explanation", std::string(200, 'x')}});
    const auto input = bank.dump();
    bank.clear();
    hasu_workspace *raw = nullptr;
    if (hasu_open(argv[2], &raw, nullptr) != HASU_OK)
        return 3;
    std::unique_ptr<hasu_workspace, decltype(&hasu_close)> db(raw, &hasu_close);
    auto import = measure(raw, "question.import", input.c_str());
    auto page = measure(raw, "question.page", R"({"limit":100,"section":"Section 2"})");
    auto search = measure(raw, "question.page", R"({"search":"Benchmark record 999"})");
    auto start = measure(raw, "exam.start", R"({"count":30})");
    auto exportTime = measure(raw, "question.export", "{}");
    db.reset();
    std::cout << count << ',' << input.size() << ',' << std::filesystem::file_size(path) << ','
              << import << ',' << page << ',' << search << ',' << start << ',' << exportTime << '\n';
    std::filesystem::remove(path);
}
