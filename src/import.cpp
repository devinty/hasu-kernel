#include "engine.hpp"
#include <algorithm>
#include <charconv>
#include <regex>
#include <sstream>
#include <set>

namespace hasu {
namespace {
std::string field_name(const std::string &name) {
    std::string result;
    for (unsigned char c : name) {
        if (c >= 'A' && c <= 'Z')
            result += static_cast<char>(c - 'A' + 'a');
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            result += static_cast<char>(c);
    }
    return result;
}

const Json &field(const Json &object, std::initializer_list<const char *> names) {
    static const Json missing;
    if (object.is_object()) {
        for (const auto *name : names) {
            for (auto it = object.begin(); it != object.end(); ++it) {
                if (field_name(it.key()) == name)
                    return *it;
            }
        }
    }
    return missing;
}

std::string text(const Json &value) {
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_primitive() && !value.is_null())
        return value.dump();
    if (value.is_object())
        return text(field(value, {"text", "value", "label", "title", "answer", "content", "html"}));
    return {};
}

std::string trim(std::string value) {
    auto first = value.find_first_not_of(" \r\n\t\f\v");
    if (first == std::string::npos)
        return {};
    return value.substr(first, value.find_last_not_of(" \r\n\t\f\v") - first + 1);
}

std::string lower(std::string value) {
    for (char &c : value) {
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    }
    return value;
}

struct Option {
    std::string label;
    std::string id;
    std::string text;
    bool correct;
};

int index_of(const Json &value, const std::vector<Option> &options, bool indexed, bool dictionary, bool onlyText) {
    auto answer = trim(text(value));
    if (answer.empty())
        return -1;
    int integer = -1;
    auto parsed = std::from_chars(answer.data(), answer.data() + answer.size(), integer);
    bool numeric = parsed.ec == std::errc() && parsed.ptr == answer.data() + answer.size() && integer >= 0;
    if (indexed && numeric)
        return integer;
    for (bool fold : {false, true}) {
        auto candidate = fold ? lower(answer) : answer;
        for (auto member : {&Option::label, &Option::id, &Option::text}) {
            if ((onlyText && member != &Option::text) || (!dictionary && member == &Option::label))
                continue;
            int match = -1;
            for (size_t i = 0; i < options.size(); ++i) {
                auto label = trim(options[i].*member);
                if ((fold ? lower(label) : label) == candidate) {
                    if (match >= 0)
                        return -2;
                    match = static_cast<int>(i);
                }
            }
            if (match >= 0)
                return match;
        }
    }
    auto folded = lower(answer);
    if (!onlyText && !dictionary && folded.size() == 1 && folded[0] >= 'a' && folded[0] <= 'z')
        return folded[0] - 'a';
    return !onlyText && !dictionary && value.is_number_integer() && numeric ? integer : -1;
}

Json choice_answers(const Json &source, const std::vector<Option> &options, bool dictionary) {
    const auto &indices = field(source, {"correctindices", "correctindexes", "answerindices", "correctindex",
                                         "answerindex", "correctoptionindex"});
    const auto &correct = field(source, {"correct"});
    const auto &answer = field(source, {"correctanswers", "correctanswer", "answer", "key", "correctoption", "solution"});
    const auto &answerText = field(source, {"correctanswertext", "correctanswertexts"});
    static const std::regex delimiter(R"([,;|&+]|\band\b)", std::regex::icase);
    int candidateIndex = 0;
    for (const auto *candidate : {&indices, &correct, &answer, &answerText}) {
        bool indexed = candidateIndex < 2;
        bool onlyText = candidateIndex++ == 3;
        if (candidate->is_null() || candidate->empty())
            continue;
        auto values = candidate->is_array() ? *candidate : Json::array({*candidate});
        std::vector<int> mapped;
        for (const auto &value : values) {
            auto index = index_of(value, options, indexed, dictionary, onlyText);
            if (index != -1) {
                mapped.push_back(index);
                continue;
            }
            auto literal = text(value);
            for (std::sregex_token_iterator part(literal.begin(), literal.end(), delimiter, -1), end; part != end; ++part)
                mapped.push_back(index_of(part->str(), options, indexed, dictionary, onlyText));
        }
        if (!mapped.empty() && std::all_of(mapped.begin(), mapped.end(), [&](int index) {
            return index >= 0 && static_cast<size_t>(index) < options.size();
        })) {
            std::sort(mapped.begin(), mapped.end());
            mapped.erase(std::unique(mapped.begin(), mapped.end()), mapped.end());
            return mapped;
        }
    }
    Json result = Json::array();
    for (size_t i = 0; i < options.size(); ++i) {
        if (options[i].correct)
            result.push_back(i);
    }
    return result;
}

void csv(std::string_view input, const Emit &emit) {
    std::vector<std::string> headers;
    std::vector<std::string> row;
    std::string cell;
    bool quoted = false, closed = false;
    auto next_cell = [&] {
        row.push_back(std::move(cell));
        cell.clear();
        closed = false;
    };
    auto next_row = [&] {
        next_cell();
        if (std::any_of(row.begin(), row.end(), [](const auto &value) { return !trim(value).empty(); }))
        {
            if (headers.empty()) {
                std::set<std::string> unique;
                for (const auto &header : row)
                    require(!field_name(header).empty() && unique.insert(field_name(header)).second,
                            "invalid or duplicate CSV header");
                headers = std::move(row);
            } else {
                require(row.size() == headers.size(), "CSV field count differs from header");
                Json object = Json::object();
                for (size_t i = 0; i < headers.size(); ++i)
                    object[headers[i]] = std::move(row[i]);
                emit(object);
            }
        }
        row.clear();
    };
    for (size_t i = 0; i < input.size(); ++i) {
        char c = input[i];
        if (quoted) {
            if (c == '"' && i + 1 < input.size() && input[i + 1] == '"') {
                cell += c;
                ++i;
            } else if (c == '"') {
                quoted = false;
                closed = true;
            } else {
                cell += c;
            }
        } else if (c == ',') {
            next_cell();
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < input.size() && input[i + 1] == '\n')
                ++i;
            next_row();
        } else if (c == '"' && cell.empty() && !closed) {
            quoted = true;
        } else {
            require(!closed && c != '"', "malformed CSV quoting");
            cell += c;
        }
    }
    require(!quoted, "unterminated CSV field");
    next_row();
}

Json structured(const Json &value) {
    if (value.is_string()) {
        auto parsed = Json::parse(value.get<std::string>(), nullptr, false);
        if (!parsed.is_discarded())
            return parsed;
    }
    return value;
}
}

void parse_import(std::string_view input, const Emit &emit, const std::function<void()> &poll) {
    if (input.starts_with("\xef\xbb\xbf")) input.remove_prefix(3);
    auto strip = [](std::string_view s) {
        auto first = s.find_first_not_of(" \t\r\n\f\v");
        return first == s.npos ? std::string_view{} : s.substr(first, s.find_last_not_of(" \t\r\n\f\v") - first + 1);
    };
    input = strip(input);
    if (input.starts_with("```") && input.ends_with("```") && input.find('\n') != input.npos) {
        auto start = input.find('\n') + 1;
        if (start <= input.size() - 3)
            input = strip(input.substr(start, input.size() - start - 3));
    }
    if (!input.starts_with('{') && !input.starts_with('[')) {
        csv(input, emit);
        return;
    }
    // The portable exporter writes a single questions array with no other fields.
    constexpr std::string_view prefix = R"({"questions":[)";
    if (input.starts_with(prefix) && input.ends_with("]}")) {
        // Only unwrap if the array closes immediately before the final brace.
        int depth = 1;
        bool quoted = false;
        for (size_t i = prefix.size(); i < input.size(); ++i) {
            if (i % 65536 == 0) poll();
            char c = input[i];
            if (quoted && c == '\\') { ++i; continue; }
            if (c == '"') quoted = !quoted;
            if (quoted) continue;
            if (c == '[') ++depth;
            if (c == ']' && --depth == 0) {
                if (i == input.size() - 2)
                    input = input.substr(prefix.size() - 1, input.size() - prefix.size());
                break;
            }
        }
    }
    if (input.starts_with('[')) {
        // Split only at top-level commas. The JSON parser validates each complete element.
        require(input.ends_with(']'), "unterminated array");
        input = strip(input.substr(1, input.size() - 2));
        if (input.empty()) return;
        size_t start = 0;
        int depth = 0;
        bool quoted = false;
        for (size_t i = 0; i < input.size(); ++i) {
            if (i % 65536 == 0) poll();
            char c = input[i];
            if (quoted && c == '\\') { ++i; continue; }
            if (c == '"') quoted = !quoted;
            if (quoted) continue;
            if (c == '[' || c == '{') ++depth;
            if (c == ']' || c == '}') --depth;
            if (c == ',' && depth == 0) {
                emit(Json::parse(input.substr(start, i - start)));
                start = i + 1;
            }
        }
        emit(Json::parse(input.substr(start)));
        return;
    }
    auto newline = input.find('\n');
    if (newline != input.npos && Json::parse(input.substr(0, newline), nullptr, false).is_object()) {
        while (!input.empty()) {
            auto end = input.find('\n');
            auto line = strip(input.substr(0, end));
            if (!line.empty()) {
                auto record = Json::parse(line);
                require(record.is_object(), "expected JSON Lines object");
                emit(record);
            }
            if (end == input.npos) break;
            input.remove_prefix(end + 1);
        }
        return;
    }
    size_t events = 0;
    emit(Json::parse(input, [&](int, Json::parse_event_t, Json &) {
        if (++events % 1024 == 0) poll();
        return true;
    }));
}

Json project_context(const Json &source) {
    return {
        {"exam", text(field(source, {"exam", "examname", "testname"}))},
        {"section", text(field(source, {"domain", "section", "category", "subject"}))},
        {"topic", text(field(source, {"module", "topic"}))},
        {"scenario", text(field(source, {"scenario", "passage", "context", "casestudy", "stimulus"}))},
    };
}

Json project_question(const Json &source) {
    auto prompt = text(field(source, {"prompt", "question", "questiontext", "questionbody", "stem", "statement", "text"}));
    if (trim(prompt).empty())
        return nullptr;
    auto item = project_context(source);
    item["prompt"] = prompt;
    item["rubric"] = text(field(source, {"rubric"}));
    item["type"] = kind(Json{{"type", field_name(text(field(source, {"type", "questiontype"})))}});
    auto type = item.at("type").get<std::string>();
    if (type == "fillintheblank")
        item["type"] = type = "fill";
    for (const auto *name : {"maxmarks", "negativemark", "tolerance"}) {
        auto value = structured(field(source, {name}));
        if (value.is_number()) {
            auto output = std::string_view(name) == "maxmarks" ? "maxMarks"
                        : std::string_view(name) == "negativemark" ? "negativeMark" : "tolerance";
            item[output] = value;
        }
    }
    item["choices"] = Json::array();
    if (type == "choice" || type == "truefalse") {
        auto raw = structured(field(source, {"choices", "options", "alternatives", "answers", "responses",
                                              "answerchoices", "answeroptions"}));
        if (type == "truefalse" && raw.empty())
            raw = Json::array({"True", "False"});
        std::vector<Option> options;
        if (raw.is_array() || raw.is_object()) {
            for (auto it = raw.begin(); it != raw.end(); ++it) {
                options.push_back({raw.is_object() ? it.key() : std::string(), text(field(*it, {"id", "key"})),
                                   text(*it), field(*it, {"correct", "iscorrect"}) == true});
                item["choices"].push_back(options.back().text);
            }
        }
        auto answerSource = source;
        for (auto it = answerSource.begin(); it != answerSource.end(); ++it) {
            static const std::set<std::string> answerFields{
                "correctindices", "correctindexes", "answerindices", "correctindex", "answerindex", "correctoptionindex",
                "correct", "correctanswers", "correctanswer", "answer", "key", "correctoption", "solution",
                "correctanswertext", "correctanswertexts"};
            if (answerFields.contains(field_name(it.key())) && it->is_string()) {
                auto decoded = structured(*it);
                if (decoded.is_array() || decoded.is_boolean())
                    *it = decoded;
            }
        }
        item["correct"] = choice_answers(answerSource, options, raw.is_object());
    } else {
        auto raw = field(source, {"correct", "answer", "correctanswer", "solution"});
        auto decoded = structured(raw);
        if (decoded.is_array())
            raw = decoded;
        auto values = raw.is_array() ? raw : Json::array({raw});
        item["correct"] = Json::array();
        for (const auto &value : values) {
            auto answer = text(value);
            if (!trim(answer).empty() && type != "descriptive")
                item["correct"].push_back(answer);
        }
    }
    return item;
}
}
