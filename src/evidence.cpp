#include "analysis.hpp"

namespace hasu {
struct EvidenceGroup {
    struct Outcome { int64_t grades = 0; bool first = false, latest = false; };
    std::map<int64_t,Outcome> seen;
    int64_t sessions = 0, lastSession = 0, correct = 0, wrong = 0, blank = 0, pending = 0;
    int64_t active = 0, available = 0, due = 0, covered = 0;

    void observe(int64_t session, int64_t id, const Json &state) {
        if (lastSession != session) {
            lastSession = session;
            ++sessions;
        }
        auto &row = seen[id];
        if (state == "blank") ++blank;
        else if (state == "pending") ++pending;
        else {
            row.latest = state == "correct";
            if (row.grades++ == 0) row.first = row.latest;
            if (row.latest) ++correct;
            else ++wrong;
        }
    }

    Json report() const {
        int64_t graded = 0, first = 0, latest = 0, improved = 0, declined = 0;
        for (const auto &[id,row] : seen) {
            if (!row.grades) continue;
            ++graded;
            first += row.first;
            latest += row.latest;
            improved += !row.first && row.latest;
            declined += row.first && !row.latest;
        }
        auto ratio = [](int64_t n, int64_t d) -> Json {
            return d ? Json(static_cast<double>(n)/static_cast<double>(d)) : Json(nullptr);
        };
        return {{"sessions",sessions},{"presentations",correct+wrong+blank+pending},
                {"correct",correct},{"wrong",wrong},{"blank",blank},{"pending",pending},
                {"graded",correct+wrong},{"uniquePresented",seen.size()},{"uniqueGraded",graded},
                {"firstCorrect",first},{"latestCorrect",latest},{"improved",improved},{"declined",declined},
                {"repeatGrades",correct+wrong-graded},{"accuracy",ratio(correct,correct+wrong)},
                {"firstAccuracy",ratio(first,graded)},{"latestAccuracy",ratio(latest,graded)},
                {"current",{{"active",active},{"eligible",available},{"due",due},{"graded",covered}}}};
    }
};

Json hierarchy(sqlite3 *db, const Json &request, const Progress &progress, bool collapse) {
    auto from = nonnegative_integer(request.value("from",Json(0)));
    auto until = nonnegative_integer(request.value("until",Json(INT64_MAX)));
    auto now = nonnegative_integer(request.at("now"));
    require(from < until && now <= 253402300799999LL,"invalid evidence times");
    auto by = request.value("by",std::string("topic"));
    require(by=="exam" || by=="section" || by=="topic" || by=="type","invalid dimension");
    std::map<std::vector<std::string>,EvidenceGroup> groups;
    EvidenceGroup total;
    auto membership = collapse ? equivalent_rows(db,progress,true) : Representatives{};
    auto representative = [&](int64_t id) {
        auto it = membership.find(id);
        return it == membership.end() ? id : it->second;
    };
    std::set<int64_t> counted, scheduled;
    auto group = [&](const Json &item) -> EvidenceGroup & {
        std::vector<std::string> path;
        if (by == "type") path.push_back(kind(item));
        else for (auto name : {"exam","section","topic"}) {
            path.push_back(item.value(name,std::string()));
            if (by == name) break;
        }
        return groups[path];
    };
    each_attempt(db,progress,[&](const Json &attempt,const Json &items) {
        const auto &result = attempt.at("result");
        auto time = nonnegative_integer(result.at("completedAt"));
        if (time < from || time >= until) return;
        auto session = nonnegative_integer(attempt.at("session"));
        for (size_t i=0;i<items.size();++i) {
            auto id = representative(nonnegative_integer(attempt.at("rows").at(i)));
            const auto &state = result.at("states").at(i);
            total.observe(session,id,state);
            group(items.at(i)).observe(session,id,state);
        }
    },true);
    Statement read(db,"SELECT q.id,q.projection,coalesce(r.payload,'null') FROM question q "
                      "LEFT JOIN review r ON r.question=q.id WHERE q.deleted=0 ORDER BY q.id");
    size_t scanned = 0;
    while (read.row()) {
        auto item = read.json(1), schedule = read.json(2);
        bool usable = eligible(item);
        if (!schedule.is_null() && (!schedule.contains("due") || !schedule.at("due").is_number_integer() ||
                schedule.at("due") < 0 || (schedule.at("due").is_number_unsigned() &&
                schedule.at("due").get<uint64_t>() > INT64_MAX)))
            throw Failure(HASU_STORAGE,"invalid review schedule");
        bool due = !schedule.is_null() && schedule.at("due").get<int64_t>() <= now;
        auto id = representative(read.integer(0));
        bool first = !collapse || counted.insert(id).second;
        if (due && collapse) due = scheduled.insert(id).second;
        for (auto *bucket : {&total,&group(item)}) {
            bucket->due += due;
            if (!first) continue;
            ++bucket->active;
            bucket->available += usable;
            auto it = bucket->seen.find(id);
            bucket->covered += it != bucket->seen.end() && it->second.grades;
        }
        if (++scanned % 256 == 0) progress.report(scanned,0);
    }
    Json output = Json::array();
    for (const auto &[path,bucket] : groups) {
        output.push_back({{"path",path},{"evidence",bucket.report()}});
        if (output.size() % 256 == 0) progress.report(output.size(),0);
    }
    Json result = {{"by",by},{"total",total.report()},{"groups",std::move(output)}};
    if (collapse) result["policy"] = "current-delivered-v1";
    return result;
}

}
