#include "analysis.hpp"
#include <algorithm>

namespace hasu {
namespace {
struct Cluster {
    std::vector<int64_t> rows;
    std::string answer;
    bool conflict = false;
};

// Do not canonicalize indistinguishable options. Even an index-resolved
// key cannot tell us whether the author intended interchangeable choices.
bool signature(const Json &item, bool appearance, std::string &shape, std::string &answer) {
    if (!eligible(item)) return false;
    auto options = choices(item), answers = key(item);
    auto type = kind(item);
    if (type == "choice" || type == "truefalse") {
        for (auto &index : answers) index = options.at(index.get<size_t>());
        std::sort(options.begin(),options.end());
        if (std::adjacent_find(options.begin(),options.end()) != options.end()) return false;
    }
    std::sort(answers.begin(),answers.end());
    answer = answers.dump();
    Json identity = Json::array({item.at("prompt"), item.value("scenario",""), type, options});
    if (!appearance) {
        identity.push_back(answers);
        for (auto field : {"exam","section","topic","rubric","maxMarks","negativeMark"})
            identity.push_back(item.value(field,Json(nullptr)));
        if (type == "numerical") identity.push_back(item.value("tolerance",0.000001));
    }
    shape = identity.dump();
    return true;
}

std::vector<Cluster> collect(sqlite3 *db, const std::string &category, bool deleted,
                             const Progress &progress) {
    require(category=="source" || category=="externalId" || category=="delivered" ||
            category=="conflict","invalid comparison category");
    bool source = category=="source" || category=="externalId";
    std::string sql = source ? "SELECT id,payload FROM question" : "SELECT id,projection FROM question";
    if (!deleted) sql += " WHERE deleted=0";
    Statement read(db,(sql+" ORDER BY id").c_str());
    std::map<std::string,size_t> index;
    std::vector<Cluster> clusters;
    size_t scanned = 0, retained = 0;
    progress.report(0,0);
    while (read.row()) {
        require(++scanned <= 500000,"duplicate scan row limit");
        if (scanned % 128 == 0) progress.report(scanned,0);
        auto item = read.json(1);
        std::string shape, answer;
        if (category=="source") shape = item.dump();
        else if (category=="externalId") {
            if (!item.contains("id") || item.at("id").is_null() || item.at("id")=="") continue;
            shape = item.at("id").dump();
        } else if (!signature(item,category=="conflict",shape,answer)) continue;
        auto [it, fresh] = index.try_emplace(std::move(shape),clusters.size());
        if (fresh) {
            retained += it->first.size() + answer.size();
            require(retained <= 134217728,"comparison key limit");
            clusters.push_back({{},std::move(answer),false});
        }
        auto &group = clusters[it->second];
        if (!fresh && group.answer != answer) group.conflict = true;
        group.rows.push_back(read.integer(0));
    }
    return clusters;
}
}

Representatives equivalent_rows(sqlite3 *db, const Progress &progress, bool includeDeleted) {
    Representatives result;
    for (const auto &group : collect(db,"delivered",includeDeleted,progress))
        if (group.rows.size()>1)
            for (auto id : group.rows) result.emplace(id,group.rows.front());
    return result;
}

Json duplicates(sqlite3 *db, const Json &request, const Progress &progress) {
    auto category = request.value("category",std::string("delivered"));
    size_t limit = bounded_integer(request.value("limit",Json(100)),1,1000);
    auto after = nonnegative_integer(request.value("after",Json(0)));
    Json groups = Json::array(), next = nullptr;
    for (const auto &group : collect(db,category,false,progress)) {
        if (group.rows.size()<2 || group.rows.front()<=after ||
            (category=="conflict" && !group.conflict)) continue;
        if (groups.size()==limit) {
            next = groups.back().at("representative");
            break;
        }
        groups.push_back({{"representative",group.rows.front()},{"rows",group.rows},
                          {"size",group.rows.size()},{"keyConflict",category=="conflict" ? Json(true) :
                          category=="delivered" ? Json(false) : Json(nullptr)}});
        progress.report(groups.size(),0);
    }
    return {{"category",category},{"groups",std::move(groups)},{"next",next}};
}
}
