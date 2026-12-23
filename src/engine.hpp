#pragma once
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include "hasu_kernel.h"

namespace hasu {
using Json = nlohmann::ordered_json;

struct Failure : std::runtime_error {
    hasu_status status;
    Failure(hasu_status code, const char *message) : std::runtime_error(message), status(code) {}
};

inline void require(bool condition, const char *message) {
    if (!condition)
        throw Failure(HASU_INVALID, message);
}

inline int bounded_integer(const Json &value, int low, int high) {
    require(value.is_number_integer(), "expected integer");
    if (value.is_number_unsigned()) {
        auto number = value.get<uint64_t>();
        require(number <= static_cast<uint64_t>(high) && number >= static_cast<uint64_t>(low), "integer out of range");
        return static_cast<int>(number);
    }
    auto number = value.get<int64_t>();
    require(number >= low && number <= high, "integer out of range");
    return static_cast<int>(number);
}

inline int64_t nonnegative_integer(const Json &value) {
    require(value.is_number_integer() && (!value.is_number_unsigned() ||
            value.get<uint64_t>() <= INT64_MAX), "expected signed 64-bit integer");
    auto number = value.get<int64_t>();
    require(number >= 0, "expected nonnegative integer");
    return number;
}

struct Progress {
    hasu_progress callback = nullptr;
    void *context = nullptr;
    void report(uint64_t completed, uint64_t total) const {
        if (callback && callback(context, completed, total))
            throw Failure(HASU_CANCELLED, "operation cancelled");
    }
};

Json parse_json(std::string_view input, bool strict = true, int limit = 256, const Progress &progress = {});
Json parse_import(std::string_view input, const Progress &progress, std::string *format = nullptr);
Json project_context(const Json &source);
std::string source_prompt(const Json &source);
struct SourceWarnings {
    bool duplicateOptionId = false, ambiguousAnswer = false, invalidMarking = false;
    bool badTolerance = false;
    size_t aliases = 0;
};
Json project_question(const Json &source, SourceWarnings *warnings = nullptr);
std::string kind(const Json &question);
Json choices(const Json &question);
Json key(const Json &question);
bool eligible(const Json &question);
Json validate_response(const Json &item, const Json &response);
Json score(const Json &questions, const Json &responses, const Json &marking);
std::vector<std::vector<int64_t>> match_groups(const Json &counts,
        const std::vector<std::vector<int64_t>> &pools, const Progress &progress);
Json bounded_quotas(const Json &,const Progress &);
Json quotas(const Json &request);
Json schedule(const Json &request);
bool writes_workspace(std::string_view name);
Json capabilities();
}
