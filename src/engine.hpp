#pragma once
#include <nlohmann/json.hpp>
#include <stdexcept>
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

Json parse_import(std::string input);
Json project_question(const Json &source);
std::string kind(const Json &question);
Json choices(const Json &question);
Json key(const Json &question);
bool eligible(const Json &question);
Json score(const Json &questions, const Json &responses, const Json &marking);
Json quotas(const Json &request);
Json schedule(const Json &request);
}
