#pragma once
#include "hasu_kernel.h"
#include <nlohmann/json.hpp>
#include <iostream>
#include <memory>

using Json = nlohmann::json;
using Workspace = std::unique_ptr<hasu_workspace, decltype(&hasu_close)>;

#define CHECK(value) do { if (!(value)) throw std::runtime_error(#value); } while (false)

inline Workspace open(const std::string &path) {
    hasu_workspace *raw = nullptr;
    CHECK(hasu_open(path.c_str(), &raw, nullptr) == HASU_OK);
    return {raw, &hasu_close};
}

inline Json call(hasu_workspace *db, const char *op, const std::string &input,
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
