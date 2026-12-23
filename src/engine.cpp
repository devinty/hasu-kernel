#include "engine.hpp"
#include <algorithm>
#include <cmath>
#include <charconv>
#include <set>
#include <limits>
#include <unicode/locid.h>
#include <unicode/uchar.h>
#include <unicode/unistr.h>

namespace hasu {
std::string kind(const Json &question) {
    auto type = question.value("type", std::string("choice"));
    if (type == "true_false")
        return "truefalse";
    if (type == "number" || type == "numeric")
        return "numerical";
    if (type == "fillblank" || type == "fill_in_the_blank")
        return "fill";
    if (type == "essay")
        return "descriptive";
    return type.empty() ? "choice" : type;
}

Json choices(const Json &question) {
    if (question.contains("choices"))
        return question.at("choices");
    return kind(question) == "truefalse" ? Json::array({"True", "False"}) : Json::array();
}

Json key(const Json &question) {
    auto value = question.value("correct", Json::array());
    if (value.is_boolean() && kind(question) == "truefalse")
        return Json::array({value.get<bool>() ? 0 : 1});
    return value.is_array() ? value : Json::array({value});
}

static std::string folded(const std::string &value) {
    auto text = icu::UnicodeString::fromUTF8(value);
    auto space = [](UChar32 c) { return u_isUWhiteSpace(c) || c == 0xfeff; };
    int first = 0, last = text.length();
    while (first < last && space(text[first]))
        ++first;
    while (last > first && space(text[last - 1]))
        --last;
    std::string result;
    icu::UnicodeString(text, first, last - first).toLower(icu::Locale::getRoot()).toUTF8String(result);
    return result;
}

static double number(const Json &value) {
    if (value.is_number())
        return value.get<double>();
    if (!value.is_string())
        return std::numeric_limits<double>::quiet_NaN();
    auto text = folded(value.get<std::string>());
    std::string_view digits(text);
    bool negative = digits.starts_with('-');
    if (negative || digits.starts_with('+'))
        digits.remove_prefix(1);
    bool hex = digits.starts_with("0x");
    if (hex)
        digits.remove_prefix(2);
    if (digits.empty() || digits.starts_with('-') || digits.starts_with('+'))
        return std::numeric_limits<double>::quiet_NaN();
    double parsed = 0;
    auto end = digits.data() + digits.size();
    auto result = std::from_chars(digits.data(), end, parsed,
                                  hex ? std::chars_format::hex : std::chars_format::general);
    if (result.ec != std::errc{} || result.ptr != end)
        return std::numeric_limits<double>::quiet_NaN();
    return negative ? -parsed : parsed;
}

bool eligible(const Json &question) {
    auto type = kind(question);
    auto correct = key(question);
    auto options = choices(question);
    if (type == "descriptive")
        return true;
    if (correct.empty())
        return false;
    return std::all_of(correct.begin(), correct.end(), [&](const Json &answer) {
        if (type == "numerical")
            return std::isfinite(number(answer));
        if (type == "fill")
            return answer.is_string() && !folded(answer.get_ref<const std::string &>()).empty();
        return (type == "choice" || type == "truefalse") && options.is_array()
            && answer.is_number_integer() && answer >= 0 && answer < options.size()
            && options.at(answer.get<size_t>()).is_string() && options.at(answer.get<size_t>()) != "";
    });
}

static std::string verdict(const Json &question, const Json &selection, const Json &response) {
    if (selection.empty() || (selection.front().is_string() && folded(selection.front().get<std::string>()).empty()))
        return response.value("checked", false) ? "wrong" : "blank";
    auto type = kind(question);
    if (type == "descriptive") {
        auto grade = response.value("grade", std::string());
        return grade == "correct" || grade == "wrong" ? grade : "pending";
    }
    auto answers = key(question);
    auto matches = [&](const Json &answer) {
        if (type == "fill")
            return folded(answer.get<std::string>()) == folded(selection.front().get<std::string>());
        if (type == "numerical")
            return std::isfinite(number(selection.front())) &&
                   std::abs(number(answer) - number(selection.front())) <= question.value("tolerance", 0.000001);
        return std::find(selection.begin(), selection.end(), answer) != selection.end();
    };
    bool typed = type == "fill" || type == "numerical";
    bool right = typed ? std::any_of(answers.begin(), answers.end(), matches)
                       : selection.size() == answers.size() && std::all_of(answers.begin(), answers.end(), matches);
    return right ? "correct" : "wrong";
}

static double marks(const Json &rule, const char *field, double fallback) {
    const double value = rule.value(field, fallback);
    require(std::isfinite(value) && value >= 0, "invalid marking value");
    return value;
}

Json validate_response(const Json &item, const Json &response) {
    require(response.is_object() && (!response.contains("checked") || response.at("checked").is_boolean()),
            "expected response object with optional boolean checked");
    auto selected = response.value("selection", Json::array());
    require(selected.is_array(), "selection must be an array");
    auto confidence = response.value("confidence", std::string());
    require(!response.contains("confidence") || confidence == "Guessing" ||
            confidence == "Unsure" || confidence == "Certain", "invalid confidence");
    auto options = choices(item);
    if (kind(item) == "choice" || kind(item) == "truefalse") {
        std::set<size_t> seen;
        for (const auto &index : selected) {
            require(index.is_number_integer() && index >= 0 && index < options.size(), "invalid choice index");
            require(seen.insert(index.get<size_t>()).second, "duplicate choice index");
        }
    } else {
        require(selected.empty() || (selected.size() == 1 && selected.front().is_string()), "invalid typed response");
    }
    return selected;
}

Json score(const Json &questions, const Json &responses, const Json &marking) {
    require(responses.is_array() && responses.size() == questions.size(), "one response per question is required");
    require(marking.is_object(), "expected marking object");
    Json states = Json::array(), sections = Json::array();
    int correct = 0, wrong = 0, blank = 0, pending = 0, gradable = 0;
    double points = 0, maximum = 0, penalty = 0, partial = 0;
    const bool profile = marking.value("profileScoring", false);
    const auto domains = marking.value("domains", Json::object());
    for (size_t i = 0; i < questions.size(); ++i) {
        const auto &item = questions[i];
        const auto &response = responses[i];
        auto selected = validate_response(item, response);
        auto options = choices(item);
        auto state = verdict(item, selected, response);
        states.push_back(state);
        correct += state == "correct";
        wrong += state == "wrong";
        blank += state == "blank";
        pending += state == "pending";
        auto section = item.value("section", std::string());
        auto group = std::find_if(sections.begin(), sections.end(), [&](const Json &row) {
            return row.at("name") == section;
        });
        if (group == sections.end()) {
            sections.push_back({{"name", section}, {"correct", 0}, {"total", 0}});
            group = std::prev(sections.end());
        }
        if (kind(item) == "descriptive" && (state == "pending" || state == "blank"))
            continue;
        ++gradable;
        (*group)["total"] = group->at("total").get<int>() + 1;
        (*group)["correct"] = group->at("correct").get<int>() + (state == "correct");
        const auto &rule = profile && domains.contains(section) ? domains.at(section) : marking;
        double available = marks(rule, "correct", 1);
        if (profile && item.contains("maxMarks") && item.at("maxMarks").is_number() && item.at("maxMarks") > 0)
            available = item.at("maxMarks").get<double>();
        maximum += available;
        if (state == "correct") {
            points += available;
        } else if (state == "blank") {
            points += marks(rule, "blank", 0);
        } else {
            auto answers = key(item);
            if (profile && rule.value("partial", false) && !options.empty() && answers.size() > 1 && !selected.empty()) {
                auto hits = std::count_if(answers.begin(), answers.end(), [&](const Json &answer) {
                    return std::find(selected.begin(), selected.end(), answer) != selected.end();
                });
                double deduction = (static_cast<double>(selected.size()) - hits) * marks(rule, "selectionPenalty", 0);
                double credit = std::max(0.0, available * (static_cast<double>(hits) / answers.size()) - deduction);
                partial += credit;
                points += credit;
                penalty += deduction;
            } else {
                double deduction = marks(rule, "wrong", 0);
                if (item.contains("negativeMark") && item.at("negativeMark").is_number() && item.at("negativeMark") >= 0)
                    deduction = item.at("negativeMark").get<double>();
                points -= deduction;
                penalty += deduction;
            }
        }
    }
    auto unused = std::remove_if(sections.begin(), sections.end(), [](const Json &row) { return row.at("total") == 0; });
    sections.erase(unused, sections.end());
    if (!profile)
        points = correct * marks(marking, "correct", 1) - penalty + (gradable - correct - wrong) * marks(marking, "blank", 0);
    require(std::isfinite(points) && std::isfinite(maximum) && std::isfinite(penalty) &&
            std::isfinite(partial), "score exceeds numeric range");
    return {{"correct", correct}, {"wrong", wrong}, {"blank", blank}, {"pending", pending},
            {"total", questions.size()}, {"gradable", gradable}, {"points", points}, {"penalty", penalty},
            {"maxPoints", maximum}, {"partialPoints", partial}, {"sections", sections}, {"states", states}};
}

static std::vector<int> distribute(const std::vector<int> &weights, int total) {
    require(weights.size() <= 10000 && total >= 0 && total <= 1000000, "invalid allocation size");
    int64_t sum = 0;
    for (int weight : weights) {
        require(weight >= 0 && weight <= 10000, "invalid weight");
        sum += weight;
    }
    struct Share { size_t index; int64_t remainder; };
    std::vector<int> counts(weights.size());
    require(sum || !total, "positive allocation requires positive weight");
    if (!sum)
        return counts;
    std::vector<Share> order;
    int remaining = total;
    for (size_t i = 0; i < weights.size(); ++i) {
        int64_t numerator = static_cast<int64_t>(weights[i]) * total;
        counts[i] = static_cast<int>(numerator / sum);
        remaining -= counts[i];
        order.push_back({i, numerator % sum});
    }
    std::stable_sort(order.begin(), order.end(), [](auto a, auto b) { return a.remainder > b.remainder; });
    for (int i = 0; i < remaining; ++i)
        ++counts[order[i].index];
    return counts;
}

// Allocate minima first, then redistribute only the overflow from
// capped groups. Each non-final pass saturates at least one group.
Json bounded_quotas(const Json &request,const Progress &progress) {
    int total=bounded_integer(request.at("total"),0,1000000);
    const auto &groups=request.at("groups");
    require(groups.is_array() && groups.size()<=128,"invalid bounded groups");
    std::vector<int> counts,weights,ceilings;
    int remaining=total;
    for (const auto &group : groups) {
        require(group.is_object(),"invalid bounded group");
        int low=bounded_integer(group.value("min",Json(0)),0,total);
        int high=bounded_integer(group.value("max",Json(total)),low,1000000);
        int weight=bounded_integer(group.value("weight",Json(1)),0,10000);
        if (group.value("excluded",false)) {
            require(!low,"excluded group has a minimum");
            high=0;
        }
        require(low<=remaining,"minimum quotas exceed total");
        remaining-=low;
        counts.push_back(low);
        weights.push_back(high==low?0:weight);
        ceilings.push_back(high);
    }
    while (remaining) {
        progress.report(total-remaining,total);
        auto shares=distribute(weights,remaining);
        for (size_t i=0;i<shares.size();++i) {
            int amount=std::min(ceilings[i]-counts[i],shares[i]);
            counts[i]+=amount;
            remaining-=amount;
            if (counts[i]==ceilings[i]) weights[i]=0;
        }
    }
    progress.report(total,total);
    return counts;
}

Json quotas(const Json &request) {
    auto total = bounded_integer(request.at("total"), 0, 1000000);
    auto mode = request.value("mode", std::string("weighted"));
    if (mode == "weighted") {
        const auto &input = request.at("weights");
        require(input.is_array() && input.size() <= 10000, "invalid weights");
        std::vector<int> weights;
        for (const auto &value : input)
            weights.push_back(bounded_integer(value, 0, 10000));
        return distribute(weights, total);
    }
    const auto &groups = request.at("groups");
    require(groups.is_array() && groups.size() <= 10000 && total >= 0 && total <= 1000000, "invalid quota groups");
    if (mode == "equal")
        return distribute(std::vector<int>(groups.size(), 1), total);
    std::vector<int> values, capacity;
    int sum = 0;
    for (const auto &group : groups) {
        if (mode == "manual") {
            auto value = bounded_integer(group.at("quota"), 0, total);
            require(value >= 0 && value <= total, "invalid manual quota");
            require(value <= total - sum, "manual quotas exceed total");
            sum += value;
            values.push_back(value);
        } else {
            require(mode == "range", "unknown quota mode");
            const auto &range = group.at("weightRange");
            require(range.is_array() && range.size() == 2, "invalid range");
            auto low = bounded_integer(range[0], 0, 10000), high = bounded_integer(range[1], 0, 10000);
            require(low >= 0 && high >= low && high <= 10000, "invalid range bounds");
            sum += low;
            values.push_back(low);
            capacity.push_back(high - low);
        }
    }
    if (mode == "manual") {
        require(sum == total, "manual quotas must add up to total");
        return values;
    }
    require(mode == "range" && sum <= 10000, "invalid range mode or minimum");
    auto extra = distribute(capacity, 10000 - sum);
    for (size_t i = 0; i < values.size(); ++i) {
        require(extra[i] <= capacity[i], "range capacities cannot satisfy blueprint");
        values[i] += extra[i];
    }
    require(sum == 10000 || std::any_of(capacity.begin(), capacity.end(), [](int value) { return value > 0; }),
            "range capacities cannot satisfy blueprint");
    return distribute(values, total);
}

Json schedule(const Json &request) {
    auto previous = request.value("previous", Json::object());
    auto rating = request.at("rating").get<std::string>();
    auto quality = rating == "Again" ? 2 : rating == "Hard" ? 3 : rating == "Good" ? 4 : rating == "Easy" ? 5 : 0;
    require(quality != 0, "unknown review rating");
    auto now = nonnegative_integer(request.at("now"));
    auto days = bounded_integer(previous.value("interval", Json(0)), 0, 1000000);
    auto count = bounded_integer(previous.value("repetitions", Json(0)), 0, 1000000);
    auto ease = previous.value("ease", 2.5);
    require(now <= 253402300799999LL && ease >= 1.3 && ease <= 1000, "review values out of range");
    auto repetitions = quality < 3 ? 0 : std::min(1000000, count + 1);
    auto interval = repetitions == 0 ? 0 : repetitions == 1 ? 1 : repetitions == 2 ? 6
                     : std::clamp(static_cast<int>(std::round(days * ease)), 1, 1000000);
    auto missed = 5 - quality;
    return {{"ease", std::clamp(ease + 0.1 - missed * (0.08 + missed * 0.02), 1.3, 1000.0)},
            {"repetitions", repetitions}, {"interval", interval},
            {"due", now + (interval ? interval * 86400000LL : 600000LL)}};
}
}
