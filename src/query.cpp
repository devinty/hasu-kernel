#include "analysis.hpp"
#include <algorithm>

namespace hasu {
Histories histories(sqlite3 *db, const Progress &progress) {
    Histories result;
    int64_t order = 0;
    each_attempt(db,progress,[&](const Json &attempt,const Json &) {
        ++order;
        const auto &states = attempt.at("result").at("states");
        for (size_t i=0;i<states.size();++i) {
            auto &row = result[nonnegative_integer(attempt.at("rows").at(i))];
            row.last = order;
            ++row.presented;
            const auto &state = states.at(i);
            if (state=="blank") ++row.blanks;
            if (state!="correct" && state!="wrong") continue;
            row.latestWrong = state=="wrong";
            row.confidentWrong = row.latestWrong && attempt.at("responses").at(i).value("confidence","")=="Certain";
            row.failures += row.latestWrong;
            if (!row.graded++) row.firstWrong = row.latestWrong;
        }
    },true);
    return result;
}

std::set<int64_t> members(sqlite3 *db, const Json &request) {
    std::set<int64_t> result;
    if (request.contains("study")) {
        Statement read(db,"SELECT rows FROM study_set WHERE id=?");
        read.bind(1,request.at("study").get<std::string>());
        if (!read.row()) throw Failure(HASU_NOT_FOUND,"unknown study set");
        auto rows = read.json(0);
        for (const auto &id : rows) result.insert(nonnegative_integer(id));
    }
    return result;
}

Json summary(int64_t id, int64_t revision, const Json &item, bool deleted) {
    const auto &prompt = item.at("prompt").get_ref<const std::string &>();
    size_t end = std::min<size_t>(160,prompt.size());
    while (end && end < prompt.size() && (prompt[end] & 0xc0)==0x80) --end;
    return {{"row",id},{"revision",revision},{"preview",prompt.substr(0,end)},
            {"promptBytes",prompt.size()},{"truncated",end<prompt.size()},{"type",kind(item)},
            {"exam",item.value("exam","")},{"section",item.value("section","")},
            {"topic",item.value("topic","")},{"optionCount",choices(item).size()},
            {"eligible",eligible(item)},{"deleted",deleted}};
}

namespace {
struct SortKey {
    int64_t value;
    std::vector<std::string> labels;
    int64_t id;
    auto operator<=>(const SortKey &) const = default;
};

Json select_page(hasu_workspace &workspace, const Json &request, const Progress &progress) {
    auto db = workspace.db;
    require(request.is_object(),"expected filters");
    static const std::set<std::string> fields = {"exam","section","topic","type","study","eligible","deleted",
        "id","attempted","graded","first","latest","due","now","missing","unresolved","duplicate",
        "sort","after","token","limit","search","scope","contains","confidentWrong"};
    for (const auto &[field,value] : request.items()) require(fields.contains(field),"unknown filter");
    auto sort = request.value("sort","row");
    require(sort=="row" || sort=="reverse" || sort=="classification" || sort=="prompt" ||
            sort=="recent" || sort=="due","unknown ordering");
    bool reverse = sort=="reverse", ordered = sort=="row" || reverse;
    auto after = nonnegative_integer(request.value("after",Json(0)));
    size_t limit = bounded_integer(request.value("limit",Json(100)),1,1000);
    nlohmann::json filters = request;
    for (auto name : {"limit","after","token"}) filters.erase(name);
    auto serialized = filters.dump();
    require(serialized.size()<=65536,"filter limit");
    auto token = generation(workspace)+"/query/"+serialized+"/";
    require(request.contains("after")==request.contains("token"),"incomplete cursor");
    if (request.contains("token") && request.at("token")!=token+std::to_string(after))
        throw Failure(HASU_CONFLICT,"restart query");
    auto now = nonnegative_integer(request.value("now",Json(0)));
    require(!request.contains("due") || request.contains("now"),"due requires now");
    require(now<=253402300799999LL,"invalid now");
    for (auto name : {"deleted","attempted","graded","eligible","due","missing","unresolved","duplicate",
                      "contains","confidentWrong"})
        require(!request.contains(name) || request.at(name).is_boolean(),"expected boolean filter");
    for (auto name : {"first","latest"})
        require(!request.contains(name) || request.at(name)=="correct" || request.at(name)=="wrong",
                "invalid graded state");
    auto scope = request.value("scope","prompt");
    require(scope=="prompt" || scope=="choices" || scope=="explanation" || scope=="all","invalid scope");
    std::vector<std::string> params;
    std::string sql = "SELECT q.id,q.revision,q.projection,coalesce(json_extract(r.payload,'$.due'),-1)";
    if (request.contains("id")) sql += ",q.payload";
    sql += " FROM question q LEFT JOIN review r ON r.question=q.id WHERE q.deleted=?";
    if (ordered) sql += reverse ? " AND q.id<?" : " AND q.id>?";
    for (std::string label : {"exam","section","topic","type"}) {
        if (!request.contains(label)) continue;
        const auto &value = request.at(label);
        auto values = value.is_array() ? value : Json::array({value});
        require(values.size()<=256,"too many alternatives");
        for (const auto &part : values) require(part.is_string(),"invalid label");
        sql += " AND q."+label+" IN (SELECT value FROM json_each(?))";
        params.push_back(values.dump());
    }
    if (request.contains("search")) {
        auto term = request.at("search").get<std::string>();
        require(term.size()<=4096 && term.find('\0')==term.npos,"invalid search");
        auto test = [&](std::string text) {
            params.push_back(term);
            return "instr(hasu_fold("+text+"),hasu_fold(?))"+(request.value("contains",false)?">0":"=1");
        };
        sql += " AND (0";
        if (scope=="prompt" || scope=="all") sql += " OR "+test("q.prompt");
        if (scope=="choices" || scope=="all")
            sql += " OR EXISTS(SELECT 1 FROM json_each(q.projection,'$.choices') WHERE "+test("value")+")";
        if (scope=="explanation" || scope=="all")
            sql += " OR (json_type(q.payload,'$.explanation')='text' AND "+test("json_extract(q.payload,'$.explanation')")+")";
        sql += ")";
    }
    bool deleted = request.value("deleted",false);
    require(!deleted || !request.contains("duplicate"),"duplicate filter requires active rows");
    auto membership = members(db,request);
    auto duplicates = request.contains("duplicate") ? equivalent_rows(db,progress,false) : Representatives{};
    bool historical = sort=="recent";
    for (auto name : {"attempted","graded","first","latest","confidentWrong"}) historical |= request.contains(name);
    auto history = historical ? histories(db,progress) : Histories{};
    auto keyFor = [&](int64_t id,const Json &item,int64_t due) {
        SortKey key{0,{},id};
        if (sort=="classification") key.labels = {item.value("exam",""),item.value("section",""),item.value("topic","")};
        if (sort=="prompt") key.labels = {item.at("prompt").get<std::string>()};
        if (sort=="recent" && history.contains(id)) key.value = -history.at(id).last;
        if (sort=="due") key.value = due<0 ? INT64_MAX : due;
        if (reverse) key.value = -id;
        return key;
    };
    SortKey pivot{};
    if (!ordered && after) {
        Statement row(db,"SELECT projection,coalesce(json_extract(r.payload,'$.due'),-1) FROM question q "
                         "LEFT JOIN review r ON r.question=q.id WHERE q.id=?");
        row.bind(1,after);
        if (!row.row()) throw Failure(HASU_CONFLICT,"missing continuation");
        pivot = keyFor(after,row.json(0),row.integer(1));
    }
    sql += reverse ? " ORDER BY q.id DESC" : " ORDER BY q.id";
    Statement read(db,sql.c_str());
    int position=1;
    read.bind(position++,deleted);
    if (ordered) read.bind(position++,reverse && !after ? INT64_MAX : after);
    for (const auto &param : params) read.bind(position++,param);
    std::map<SortKey,Json> page;
    size_t scanned=0, retained=0;
    auto bytes = [](const SortKey &key) {
        size_t size=0;
        for (const auto &part : key.labels) size+=part.size();
        return size;
    };
    auto passes = [&](const char *field,bool value) { return !request.contains(field) || request.at(field)==value; };
    while (read.row()) {
        if (++scanned%128==0) progress.report(scanned,0);
        auto id=read.integer(0), due=read.integer(3);
        if (request.contains("study") && !membership.contains(id)) continue;
        if (!passes("due",due>=0 && due<=now) || !passes("duplicate",duplicates.contains(id))) continue;
        History h = history.contains(id) ? history.at(id) : History{};
        if (!passes("attempted",h.presented) || !passes("graded",h.graded) ||
            !passes("confidentWrong",h.confidentWrong)) continue;
        if (request.contains("first") && (!h.graded || request.at("first")!=(h.firstWrong?"wrong":"correct"))) continue;
        if (request.contains("latest") && (!h.graded || request.at("latest")!=(h.latestWrong?"wrong":"correct"))) continue;
        if (request.contains("id")) {
            auto source=read.json(4);
            if (!source.contains("id") || source.at("id").dump()!=request.at("id").dump()) continue;
        }
        auto item=read.json(2);
        bool available=eligible(item);
        if (!passes("eligible",available) || !passes("unresolved",!available) ||
            !passes("missing",item.value("exam","").empty() || item.value("section","").empty() ||
                item.value("topic","").empty())) continue;
        auto key=keyFor(id,item,due);
        if (!ordered && after && key<=pivot) continue;
        if (page.size()>limit && key>=page.rbegin()->first) continue;
        retained+=bytes(key);
        page.emplace(std::move(key),summary(id,read.integer(1),item,deleted));
        if (page.size()>limit+1) {
            retained-=bytes(page.rbegin()->first);
            page.erase(std::prev(page.end()));
        }
        require(retained<=16777216,"sort key limit");
        if (ordered && page.size()>limit) break;
    }
    Json items=Json::array(), next=nullptr;
    for (auto &[key,item] : page) {
        if (items.size()==limit) { next=items.back().at("row"); break; }
        items.push_back(std::move(item));
    }
    return {{"items",std::move(items)},{"next",next},{"token",token+next.dump()}};
}
}

Json query(hasu_workspace &workspace,const Json &request,const Progress &progress) {
    progress.report(0,0);
    ScanProgress scan(workspace.db,progress);
    try { return select_page(workspace,request,progress); }
    catch (const Failure &) {
        if (scan.cancelled) throw Failure(HASU_CANCELLED,"query cancelled");
        throw;
    }
}
}
