#include "analysis.hpp"
#include <cmath>

namespace hasu {
namespace {
Json ratio(double n,double d,double scale=1) {
    if (!d) return nullptr;
    double result=n/d*scale;
    return std::isfinite(result) ? Json(result) : Json(nullptr);
}
}

Json scoring(sqlite3 *db,const Json &request,const Progress &progress) {
    auto id=nonnegative_integer(request.at("session"));
    Statement read(db,"SELECT snapshot,result IS NOT NULL,result,responses FROM session WHERE id=?");
    read.bind(1,id);
    if (!read.row()) throw Failure(HASU_NOT_FOUND,"unknown session");
    if (!read.integer(1)) throw Failure(HASU_CONFLICT,"session still open");
    auto snapshot=read.json(0), stored=read.json(2), responses=read.json(3);
    check_snapshot(snapshot);
    const auto &rows=snapshot.at("rows"), &items=snapshot.at("items"), &marking=snapshot.at("marking");
    check_lengths(stored,responses,rows);
    bool captured=snapshot.contains("sourceRevisions");
    if (captured && (!snapshot.at("sourceRevisions").is_array() || snapshot.at("sourceRevisions").size()!=rows.size()))
        throw Failure(HASU_STORAGE,"invalid snapshot provenance");
    Json unavailable={{"session",id},{"result",stored},{"basis","unavailable"},{"items",nullptr}};
    progress.report(0,rows.size());
    try {
        auto replay=score(items,responses,marking);
        for (const auto &[name,value] : replay.items())
            if (!stored.contains(name) || stored.at(name)!=value) return unavailable;
    } catch (const Json::exception &) { return unavailable; }
      catch (const Failure &e) {
        if (e.status!=HASU_INVALID) throw;
        return unavailable;
    }
    Statement source(db,"SELECT payload FROM question WHERE id=?1 AND revision=?2 UNION ALL "
                        "SELECT payload FROM archive WHERE question=?1 AND revision=?2");
    Json details=Json::array();
    bool profile=marking.value("profileScoring",false);
    for (size_t i=0;i<rows.size();++i) {
        const auto &item=items.at(i);
        const auto &state=stored.at("states").at(i);
        auto single=score(Json::array({item}),Json::array({responses.at(i)}),marking);
        auto section=item.value("section","");
        bool domain=profile && marking.contains("domains") && marking.at("domains").contains(section);
        const auto &rule=domain ? marking.at("domains").at(section) : marking;
        bool partial=profile && state=="wrong" && rule.value("partial",false) &&
                     !choices(item).empty() && key(item).size()>1 &&
                     responses.at(i).contains("selection") && !responses.at(i).at("selection").empty();
        Json revision=nullptr, explanation=nullptr;
        std::string origin="unknownRevision";
        if (captured) {
            revision=snapshot.at("sourceRevisions").at(i);
            source.bind(1,nonnegative_integer(rows.at(i)));
            source.bind(2,nonnegative_integer(revision));
            if (!source.row()) throw Failure(HASU_STORAGE,"missing snapshot revision");
            auto original=source.json(0);
            origin="absent";
            if (original.contains("explanation") && original.at("explanation").is_string()) {
                explanation=original.at("explanation");
                origin="snapshotRevision";
            }
            source.reset();
        }
        details.push_back({{"row",rows.at(i)},{"revision",revision},{"state",state},
            {"reason",partial ? Json("partialRule") : state},{"policy",domain?"domain":profile?"profile":"standard"},
            {"earned",single.at("points")},{"available",single.at("maxPoints")},{"deduction",single.at("penalty")},
            {"partial",single.at("partialPoints")},{"explanation",explanation},{"explanationSource",origin}});
        progress.report(i+1,rows.size());
    }
    double correct=stored.at("correct").get<double>();
    return {{"session",id},{"basis","verifiedReplay"},{"result",stored},{"items",std::move(details)},
            {"accuracy",ratio(correct,correct+stored.at("wrong").get<double>())},
            {"scorePercent",ratio(stored.at("points").get<double>(),stored.at("maxPoints").get<double>(),100)}};
}
}
