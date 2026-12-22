#include "analysis.hpp"
#include <algorithm>
#include <tuple>

namespace hasu {
namespace {
using Path = std::vector<std::string>;
struct Pool {
    int64_t graded=0, first=0, latest=0, failures=0, certain=0, due=0, repeat=0;
    size_t available=0;
};
struct Candidate {
    int64_t row, group, due;
    History history;
    Pool *pool;
    bool ready;
};

std::string plan_token(hasu_workspace &workspace,const Json &rows) {
    return generation(workspace)+"#plan/"+rows.dump();
}

template<class Key>
void order(std::vector<const Candidate *> &items,Key key) {
    std::sort(items.begin(),items.end(),[&](auto a,auto b) {
        return key(*a)<key(*b);
    });
}
}

Json start_plan(hasu_workspace &workspace,const Json &request,const Progress &progress) {
    if (request.at("token")!=plan_token(workspace,request.at("rows")))
        throw Failure(HASU_CONFLICT,"refresh practice plan");
    Json input={{"rows",request.at("rows")},{"marking",request.value("marking",Json::object())}};
    return practice(workspace.db,input,progress);
}

Json planning(hasu_workspace &workspace,const Json &request,const Progress &progress,bool recommend) {
    auto now=nonnegative_integer(request.at("now"));
    require(now<=253402300799999LL,"invalid plan time");
    auto policy=request.value("policy","daily");
    static const std::set<std::string> policies={"daily","adaptive-v2","incorrect","blank","unseen",
        "ungraded","firstWrong","latestWrong","due","lowEvidence","balanced","confidentWrong"};
    require(policies.contains(policy),"unknown practice policy");
    int limit=bounded_integer(request.value("limit",Json(20)),1,10000);
    int minSample=bounded_integer(request.value("minimum",Json(5)),1,10000);
    int threshold=bounded_integer(request.value("percent",Json(70)),0,100);
    int maxNew=bounded_integer(request.value("maxNew",Json(limit)),0,10000);
    int dueBudget=bounded_integer(request.value("dueBudget",Json(limit)),0,10000);
    int weakBudget=bounded_integer(request.value("weakBudget",Json(limit)),0,10000);
    auto duplicate=request.value("identity","row");
    require(duplicate=="row" || duplicate=="delivered","invalid identity");
    require(!recommend || duplicate=="row","recommendations use row identity");
    auto db=workspace.db;
    std::set<Path> exclusions;
    auto excluded=request.value("exclude",Json::array());
    require(excluded.is_array() && excluded.size()<=1000,"invalid exclusions");
    for (const auto &p : excluded) {
        require(p.is_array() && p.size()==3,"expected exam section topic path");
        exclusions.insert(p.get<Path>());
    }
    for (auto field : {"exam","section","topic"})
        require(!request.contains(field) || request.at(field).is_string(),"invalid label");
    auto allowed=members(db,request);
    auto equivalent=duplicate=="row" ? Representatives{} : equivalent_rows(db,progress,false);
    auto evidence=histories(db,progress);
    std::map<Path,Pool> pools;
    std::vector<Candidate> items;
    Statement read(db,"SELECT q.id,q.projection,coalesce(json_extract(r.payload,'$.due'),-1) "
                      "FROM question q LEFT JOIN review r ON r.question=q.id WHERE q.deleted=0 ORDER BY q.id");
    size_t scanned=0;
    while (read.row()) {
        if (++scanned%128==0) progress.report(scanned,0);
        auto row=read.integer(0), due=read.integer(2);
        if (request.contains("study") && !allowed.contains(row)) continue;
        auto item=read.json(1);
        if (!eligible(item)) continue;
        Path path;
        bool match=true;
        for (auto field : {"exam","section","topic"}) {
            path.push_back(item.value(field,""));
            if (request.contains(field) && request.at(field)!=path.back()) match=false;
        }
        if (!match || exclusions.contains(path)) continue;
        require(items.size()<500000,"practice candidate limit");
        auto it=pools.try_emplace(std::move(path)).first;
        auto &pool=it->second;
        History h=evidence.contains(row)?evidence.at(row):History{};
        bool ready=due>=0 && due<=now;
        ++pool.available;
        pool.graded+=h.graded>0;
        pool.first+=h.graded && !h.firstWrong;
        pool.latest+=h.graded && !h.latestWrong;
        pool.failures+=h.latestWrong;
        pool.certain+=h.confidentWrong;
        pool.due+=ready;
        pool.repeat+=h.failures>=2;
        items.push_back({row,equivalent.contains(row)?equivalent.at(row):row,due,h,&pool,ready});
    }
    if (recommend) {
        Json suggestions=Json::array();
        size_t total=0;
        for (const auto &[path,p] : pools) {
            Json reasons=Json::array();
            if (p.certain) reasons.push_back("confidentWrong");
            if (p.due) reasons.push_back("due");
            if (p.repeat) reasons.push_back("repeatedErrors");
            if (p.failures) reasons.push_back("latestWrong");
            if (p.graded<minSample) reasons.push_back("insufficientEvidence");
            else {
                if (100*p.first<threshold*p.graded) reasons.push_back("lowFirst");
                if (100*p.latest<threshold*p.graded) reasons.push_back("lowLatest");
            }
            if (100*p.graded<threshold*static_cast<int64_t>(p.available)) reasons.push_back("lowCoverage");
            if (reasons.empty()) continue;
            if (++total>1000) continue;
            Json plan={{"exam",path[0]},{"section",path[1]},{"topic",path[2]},{"policy","adaptive-v2"},
                       {"limit",limit},{"now",now}};
            if (request.contains("study")) plan["study"]=request.at("study");
            suggestions.push_back({{"path",path},{"reasons",reasons},{"graded",p.graded},{"firstCorrect",p.first},
                {"latestCorrect",p.latest},{"latestWrong",p.failures},{"confidentWrong",p.certain},
                {"repeatedErrors",p.repeat},{"due",p.due},{"available",p.available},
                {"shortfall",std::max<int64_t>(0,limit-static_cast<int64_t>(p.available))},{"plan",plan}});
        }
        return {{"minimum",minSample},{"percent",threshold},{"total",total},{"suggestions",suggestions}};
    }
    std::vector<const Candidate *> ranked;
    for (const auto &item : items) ranked.push_back(&item);
    Json rows=Json::array(), reasons=Json::array(), counts=Json::object();
    std::set<int64_t> selected;
    int left=limit,newLeft=maxNew;
    auto take=[&](const Candidate &item,const std::string &reason) {
        if (!left || (!item.history.presented && !newLeft) || !selected.insert(item.group).second) return false;
        if (!item.history.presented) --newLeft;
        --left;
        rows.push_back(item.row);
        reasons.push_back(reason);
        counts[reason]=counts.value(reason,0)+1;
        return true;
    };
    progress.report(0,items.size());
    if (policy=="daily") {
        order(ranked,[](const Candidate &c){return std::pair(c.due,c.row);});
        for (auto c : ranked) if (dueBudget && c->ready && take(*c,"due")) --dueBudget;
    }
    int64_t presentations=0;
    for (auto c : ranked) presentations+=c->history.presented;
    // With one-item sessions every third presentation gives an unseen row
    // precedence. Larger queues interleave distinct paths below.
    bool explore=policy=="adaptive-v2" && presentations%3==2;
    order(ranked,[&](const Candidate &c) {
        const auto &h=c.history;
        return std::tuple(explore && h.presented!=0,!h.confidentWrong,!h.latestWrong,!c.ready,h.presented!=0,
                          -h.failures,h.last,c.row);
    });
    // Interleave hierarchy paths one item per round, preserving rank within each round.
    std::map<const Pool *,size_t> depth;
    std::vector<std::vector<const Candidate *>> rounds;
    std::set<int64_t> queued;
    size_t done=0;
    for (auto c : ranked) {
        if (++done%256==0) progress.report(done,items.size());
        const auto &h=c->history;
        bool match=policy=="balanced" || policy=="adaptive-v2" ||
            (policy=="incorrect" && h.failures) || (policy=="blank" && h.blanks) ||
            (policy=="unseen" && !h.presented) || (policy=="ungraded" && !h.graded) ||
            (policy=="firstWrong" && h.firstWrong) || (policy=="latestWrong" && h.latestWrong) ||
            (policy=="due" && c->ready) || (policy=="lowEvidence" && c->pool->graded<minSample) ||
            (policy=="confidentWrong" && h.confidentWrong) ||
            (policy=="daily" && !c->ready && (h.latestWrong || !h.presented));
        if (!match || (!newLeft && !h.presented) || selected.contains(c->group) || !queued.insert(c->group).second) continue;
        auto level=depth[c->pool]++;
        if (rounds.size()==level) rounds.emplace_back();
        rounds[level].push_back(c);
    }
    for (auto &round : rounds) {
        if (!left) break;
        for (auto c : round) {
            if (!left) break;
            const auto &h=c->history;
            if (policy=="daily" && h.latestWrong && !weakBudget) continue;
            auto reason=h.confidentWrong?"confidentWrong":h.latestWrong?"latestWrong":
                        c->ready?"due":!h.presented?"unseen":"coverage";
            if (take(*c,policy=="daily" || policy=="adaptive-v2" ? reason : policy) && h.latestWrong)
                --weakBudget;
        }
    }
    progress.report(items.size(),items.size());
    return {{"policy",policy},{"identity",duplicate},{"rows",rows},{"reasons",reasons},{"counts",counts},
            {"shortfall",left},{"token",plan_token(workspace,rows)}};
}
}
