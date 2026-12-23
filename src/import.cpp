#include "engine.hpp"
#include <algorithm>
#include <charconv>
#include <regex>
#include <locale>
#include <cmath>
#include <set>

namespace hasu {
namespace {
// The JSON library falls back to double on integer overflow. Only revisit
// successfully parsed documents with a float large enough for that fallback.
void check_integer_literals(std::string_view input) {
    bool quoted = false;
    for (size_t i = 0; i < input.size(); ++i) {
        if (quoted && input[i] == '\\') {
            ++i;
        } else if (input[i] == '"') {
            quoted = !quoted;
        } else if (!quoted && (input[i] == '-' || (input[i] >= '0' && input[i] <= '9'))) {
            auto end = input.find_first_not_of("0123456789+-.eE", i);
            if (end == input.npos) end = input.size();
            auto number = input.substr(i, end - i);
            if (number.size() >= 19 && number.find_first_of(".eE") == number.npos) {
                int64_t negative;
                uint64_t positive;
                auto last = number.data() + number.size();
                auto parsed = number.front() == '-' ? std::from_chars(number.data(), last, negative)
                                                    : std::from_chars(number.data(), last, positive);
                require(parsed.ec == std::errc{}, "integer outside 64-bit range, quote large identifiers");
            }
            i = end - 1;
        }
    }
}
}

Json parse_json(std::string_view input, bool strict, int limit, const Progress &progress) {
    size_t events = 0;
    bool largeFloat = false;
    // Bound recursive copies and serialization, including opaque metadata.
    // Most stored objects have only a handful of keys. Avoid allocating
    // one tree node per key there, while bounding linear duplicate checks
    // for larger untrusted metadata objects.
    struct ObjectKeys {
        std::vector<std::string> small;
        std::set<std::string> extra;
        bool insert(const std::string &key) {
            if (std::find(small.begin(),small.end(),key)!=small.end()) return false;
            if (small.size()==16) return extra.insert(key).second;
            if (small.empty()) small.reserve(16);
            small.push_back(key);
            return true;
        }
    };
    std::vector<ObjectKeys> keys;
    auto check = [&](int depth, Json::parse_event_t event, Json &value) {
        if (progress.callback && ++events % 256 == 0) progress.report(0, 0);
        if (event == Json::parse_event_t::value && value.is_number_float() &&
            std::abs(value.get<double>()) >= 0x1p63) largeFloat = true;
        require(depth <= limit, "JSON nesting is too deep");
        if (event == Json::parse_event_t::object_start)
            keys.emplace_back();
        else if (event == Json::parse_event_t::object_end)
            keys.pop_back();
        else if (event == Json::parse_event_t::key)
            require(keys.back().insert(value.get_ref<const std::string &>()), "duplicate JSON key");
        return true;
    };
    auto result = Json::parse(input, check, strict);
    // A non-strict scalar can be a plain text answer probed by structured().
    if (largeFloat && !result.is_discarded() && (strict || !result.is_number()))
        check_integer_literals(input);
    return result;
}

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
    const Json *fallback = &missing;
    if (object.is_object()) {
        for (const auto *name : names) {
            for (auto it = object.begin(); it != object.end(); ++it) {
                if (field_name(it.key()) != name)
                    continue;
                // Sparse CSV columns must not shadow a populated alias.
                if (fallback == &missing)
                    fallback = &*it;
                if (it->is_null())
                    continue;
                if (it->is_string() && it->get_ref<const std::string &>().find_first_not_of(" \t\r\n\f\v") == std::string::npos)
                    continue;
                return *it;
            }
        }
    }
    return *fallback;
}

const Json &option_field(const Json &source) {
    return field(source, {"choices", "options", "alternatives", "answers", "responses",
                          "answerchoices", "answeroptions"});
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

int index_of(const Json &value, const std::vector<Option> &options, bool indexed, bool dictionary, bool onlyText, bool indexOnly) {
    auto answer = trim(text(value));
    if (answer.empty())
        return -1;
    int integer = -1;
    auto parsed = std::from_chars(answer.data(), answer.data() + answer.size(), integer);
    bool numeric = parsed.ec == std::errc() && parsed.ptr == answer.data() + answer.size() && integer >= 0;
    if (indexed && numeric)
        return integer;
    if (indexOnly) return -1;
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

Json choice_answers(const Json &source, const std::vector<Option> &options, bool dictionary, SourceWarnings *warnings) {
    const auto &indices = field(source, {"correctindices", "correctindexes", "answerindices", "correctindex",
                                         "answerindex", "correctoptionindex"});
    const auto &correct = field(source, {"correct"});
    const auto &answer = field(source, {"correctanswers", "correctanswer", "answer", "key", "correctoption", "solution"});
    const auto &answerText = field(source, {"correctanswertext", "correctanswertexts"});
    static const auto delimiter = [] {
        std::regex pattern;
        pattern.imbue(std::locale::classic());
        pattern.assign(R"([,;|&+]|\band\b)", std::regex::icase);
        return pattern;
    }();
    for (const auto *candidate : {&indices, &correct, &answer, &answerText}) {
        if (candidate->is_null() || (candidate->is_array() && candidate->empty()) ||
            (candidate->is_string() && trim(text(*candidate)).empty()))
            continue;
        // A populated key is authoritative. Never fall through from an
        // invalid index or ambiguous label to another alias or option flag.
        const auto resolve = [&](const Json &part) {
            int index = index_of(part, options, candidate == &indices || candidate == &correct,
                            dictionary, candidate == &answerText, candidate == &indices);
            if (warnings && index == -2) warnings->ambiguousAnswer = true;
            return index;
        };
        auto values = candidate->is_array() ? *candidate : Json::array({*candidate});
        std::vector<int> mapped;
        for (const auto &value : values) {
            auto index = resolve(value);
            if (index != -1) {
                mapped.push_back(index);
                continue;
            }
            // Prefer a complete literal match. Splitting explicitly keeps
            // trailing empty parts, which regex_token_iterator discarded.
            auto literal = text(value);
            size_t start = 0;
            for (std::sregex_iterator part(literal.begin(), literal.end(), delimiter), end; part != end; ++part) {
                auto position = static_cast<size_t>(part->position());
                mapped.push_back(resolve(literal.substr(start, position - start)));
                start = position + part->length();
            }
            mapped.push_back(resolve(literal.substr(start)));
        }
        if (mapped.empty() || !std::all_of(mapped.begin(), mapped.end(), [&](int index) {
                return index >= 0 && static_cast<size_t>(index) < options.size();
            }))
            return Json::array();
        std::sort(mapped.begin(), mapped.end());
        mapped.erase(std::unique(mapped.begin(), mapped.end()), mapped.end());
        return mapped;
    }
    Json result = Json::array();
    for (size_t i = 0; i < options.size(); ++i) {
        if (options[i].correct)
            result.push_back(i);
    }
    return result;
}

Json csv(std::string_view input, const Progress &progress) {
    std::vector<std::vector<std::string>> rows;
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
            rows.push_back(std::move(row));
        row.clear();
    };
    for (size_t i = 0; i < input.size(); ++i) {
        if (i % 16384 == 0) progress.report(0, 0);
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
    require(rows.size() > 1, "expected JSON, JSON Lines or question CSV");
    Json output = Json::array();
    const auto &headers = rows.front();
    std::set<std::string> unique;
    for (const auto &header : headers)
        require(!field_name(header).empty() && unique.insert(field_name(header)).second, "invalid or duplicate CSV header");
    for (size_t i = 1; i < rows.size(); ++i) {
        if (i % 256 == 0) progress.report(0, 0);
        require(rows[i].size() == headers.size(), "CSV field count differs from header");
        Json object = Json::object();
        for (size_t fieldIndex = 0; fieldIndex < headers.size(); ++fieldIndex)
            object[headers[fieldIndex]] = rows[i][fieldIndex];
        output.push_back(std::move(object));
    }
    return output;
}

Json structured(const Json &value) {
    if (value.is_string()) {
        auto parsed = parse_json(value.get_ref<const std::string &>(), false);
        if (!parsed.is_discarded())
            return parsed;
    }
    return value;
}
}

Json parse_import(std::string_view input, const Progress &progress, std::string *format) {
    if (input.starts_with("\xef\xbb\xbf")) input.remove_prefix(3);
    constexpr auto space = " \t\r\n\f\v";
    auto first = input.find_first_not_of(space);
    require(first != input.npos, "empty question document");
    if (input.substr(first).starts_with("```")) {
        auto last = input.find_last_not_of(space);
        auto newline = input.find('\n', first);
        if (newline != input.npos && newline + 3 <= last && input.substr(last - 2, 3) == "```")
            input = input.substr(newline + 1, last - newline - 3);
    }
    auto root = parse_json(input, false, 256, progress);
    if (!root.is_discarded()) {
        if (format) *format = "json";
        return root;
    }
    auto remaining = input;
    Json records = Json::array();
    while (!remaining.empty()) {
        auto end = remaining.find('\n');
        auto line = remaining.substr(0, end);
        remaining.remove_prefix(end == remaining.npos ? remaining.size() : end + 1);
        if (line.find_first_not_of(space) == line.npos) continue;
        if (records.size() % 128 == 0) progress.report(0, 0);
        auto record = parse_json(line, false, 256, progress);
        if (record.is_discarded() || !record.is_object()) {
            require(records.empty(), "invalid JSON Lines record");
            if (format) *format = "csv";
            return csv(input, progress);
        }
        records.push_back(std::move(record));
    }
    if (format) *format = "jsonl";
    return records;
}

Json project_context(const Json &source) {
    return {
        {"exam", text(field(source, {"exam", "examname", "testname"}))},
        {"section", text(field(source, {"domain", "section", "category", "subject"}))},
        {"topic", text(field(source, {"module", "topic"}))},
        {"scenario", text(field(source, {"scenario", "passage", "context", "casestudy", "stimulus"}))}
    };
}

std::string source_prompt(const Json &source) {
    auto prompt = text(field(source, {"prompt", "question", "questiontext", "questionbody", "stem", "statement"}));
    // A collection's generic text can be a heading, not a question.
    if (trim(prompt).empty() && source.contains("questions"))
        return {};
    if (trim(prompt).empty())
        prompt = text(field(source, {"text"}));
    if (trim(prompt).empty()) {
        // Never recurse into option objects as if they were independent questions.
        require(option_field(source).is_null(), "missing question prompt");
        return {};
    }
    return prompt;
}

Json project_question(const Json &source, SourceWarnings *warnings) {
    auto prompt = source_prompt(source);
    if (prompt.empty()) return nullptr;
    auto item = project_context(source);
    item["prompt"] = prompt;
    item["rubric"] = text(field(source, {"rubric"}));
    item["type"] = kind(Json{{"type", field_name(text(field(source, {"type", "questiontype"})))}});
    auto type = item.at("type").get<std::string>();
    if (type == "fillintheblank")
        item["type"] = type = "fill";
    bool invalidTolerance = false;
    for (const auto *name : {"maxmarks", "negativemark", "tolerance"}) {
        const auto &raw = field(source, {name});
        auto value = structured(raw);
        if (type == "numerical" && std::string_view(name) == "tolerance" && !raw.is_null() &&
            !(raw.is_string() && trim(text(raw)).empty()) && !value.is_number())
            invalidTolerance = true;
        if (warnings && !raw.is_null() && !(raw.is_string() && trim(text(raw)).empty())) {
            if (std::string_view(name) == "tolerance") warnings->badTolerance = invalidTolerance;
            else if (!value.is_number() || value < 0 || (std::string_view(name) == "maxmarks" && value == 0))
                warnings->invalidMarking = true;
        }
        if (value.is_number()) {
            auto output = std::string_view(name) == "maxmarks" ? "maxMarks"
                        : std::string_view(name) == "negativemark" ? "negativeMark" : "tolerance";
            item[output] = value;
        }
    }
    item["choices"] = Json::array();
    if (type == "choice" || type == "truefalse") {
        auto raw = structured(option_field(source));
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
        if (warnings) {
            std::set<std::string> identifiers;
            for (const auto &option : options) {
                auto id = trim(option.id);
                if (!id.empty() && !identifiers.insert(id).second) warnings->duplicateOptionId = true;
            }
        }
        auto answerSource = source;
        for (auto it = answerSource.begin(); it != answerSource.end(); ++it) {
            static const std::set<std::string> answerFields{
                "correctindices", "correctindexes", "answerindices", "correctindex", "answerindex", "correctoptionindex",
                "correct", "correctanswers", "correctanswer", "answer", "key", "correctoption", "solution",
                "correctanswertext", "correctanswertexts"};
            if (!answerFields.contains(field_name(it.key()))) continue;
            if (warnings && !it->is_null() && !(it->is_string() && trim(text(*it)).empty()))
                ++warnings->aliases;
            if (it->is_string()) {
                auto decoded = structured(*it);
                if (decoded.is_array() || decoded.is_boolean())
                    *it = decoded;
            }
        }
        item["correct"] = choice_answers(answerSource, options, raw.is_object(), warnings);
    } else {
        if (warnings) {
            for (auto name : {"correct","answer","correctanswer","solution"}) {
                const auto &candidate = field(source,{name});
                if (!candidate.is_null() && !(candidate.is_string() && trim(text(candidate)).empty()))
                    ++warnings->aliases;
            }
        }
        auto raw = field(source, {"correct", "answer", "correctanswer", "solution"});
        auto decoded = structured(raw);
        if (decoded.is_array())
            raw = decoded;
        auto values = raw.is_array() ? raw : Json::array({raw});
        item["correct"] = Json::array();
        for (const auto &value : values) {
            auto answer = text(value);
            if (type == "descriptive") break;
            if (trim(answer).empty() || invalidTolerance) {
                item["correct"].clear();
                break;
            }
            item["correct"].push_back(answer);
        }
    }
    return item;
}
}
