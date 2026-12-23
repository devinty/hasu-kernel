#include "analysis.hpp"
#include <algorithm>

namespace hasu {
void check_schedule(const Json &value) {
    try {
        nonnegative_integer(value.at("due"));
        bounded_integer(value.at("interval"),0,1000000);
        bounded_integer(value.at("repetitions"),0,1000000);
        auto ease=value.at("ease").get<double>();
        require(ease>=1.3 && ease<=1000,"invalid ease");
    } catch (const Json::exception &) {
        throw Failure(HASU_STORAGE,"invalid schedule shape");
    } catch (const Failure &) {
        throw Failure(HASU_STORAGE,"invalid schedule state");
    }
}

Json guarded_review(hasu_workspace &workspace, const Json &request, const Progress &progress, bool write) {
    auto id = nonnegative_integer(request.at("row"));
    auto db = workspace.db;
    progress.report(0,1);
    Statement read(db,"SELECT deleted,coalesce(r.payload,'null'),r.question IS NOT NULL FROM question q "
                      "LEFT JOIN review r ON q.id=r.question WHERE q.id=?");
    read.bind(1,id);
    if (!read.row()) throw Failure(HASU_NOT_FOUND,"unknown review row");
    if (read.integer(0)) throw Failure(HASU_CONFLICT,"hidden review row");
    auto previous=read.json(1);
    if (read.integer(2)) check_schedule(previous);
    auto token=generation(workspace)+"#review/"+std::to_string(id);
    if (write) {
        if (request.at("token")!=token) throw Failure(HASU_CONFLICT,"reload review");
        Json input={{"now",request.at("now")},{"rating",request.at("rating")}};
        if (!previous.is_null()) input["previous"]=previous;
        previous=schedule(input);
        Statement update(db,"INSERT INTO review(question,payload) VALUES(?,?) "
                            "ON CONFLICT(question) DO UPDATE SET payload=excluded.payload");
        update.bind(1,id);
        update.bind(2,previous.dump());
        update.row();
        token=generation(workspace)+"#review/"+std::to_string(id);
    }
    progress.report(1,1);
    return {{"row",id},{"schedule",previous},{"token",token}};
}

Json set_summary(sqlite3 *db,const Json &request,const Progress &progress) {
    auto now=nonnegative_integer(request.at("now"));
    require(now<=253402300799999LL,"invalid timestamp");
    auto history=histories(db,progress);
    Statement set(db,"SELECT rows FROM study_set WHERE id=?");
    set.bind(1,request.at("id").get<std::string>());
    if (!set.row()) throw Failure(HASU_NOT_FOUND,"unknown set");
    auto rows=set.json(0);
    Statement row(db,"SELECT deleted,projection,coalesce(json_extract(r.payload,'$.due'),-1) FROM question q "
                     "LEFT JOIN review r ON q.id=r.question WHERE q.id=?");
    Json hidden=Json::array(), missing=Json::array(), unresolved=Json::array();
    size_t active=0, presented=0, graded=0, due=0, done=0;
    for (const auto &value : rows) {
        auto id=nonnegative_integer(value);
        row.bind(1,id);
        if (!row.row()) missing.push_back(id);
        else if (row.integer(0)) hidden.push_back(id);
        else {
            ++active;
            if (!eligible(row.json(1))) unresolved.push_back(id);
            due+=row.integer(2)>=0 && row.integer(2)<=now;
            if (history.contains(id)) {
                ++presented;
                graded+=history.at(id).graded!=0;
            }
        }
        row.reset();
        progress.report(++done,rows.size());
    }
    return {{"members",rows.size()},{"active",active},{"hidden",hidden},{"missing",missing},
            {"unresolved",unresolved},{"available",active-unresolved.size()},
            {"presented",presented},{"graded",graded},{"due",due}};
}

Json set_edit(hasu_workspace &workspace,const Json &request,const Progress &progress) {
    auto db=workspace.db;
    auto id=request.at("id").get<std::string>();
    if (request.at("token")!=generation(workspace)+"/"+id) throw Failure(HASU_CONFLICT,"reload set");
    Statement set(db,"SELECT rows FROM study_set WHERE id=?");
    set.bind(1,id);
    if (!set.row()) throw Failure(HASU_NOT_FOUND,"unknown set");
    auto current=set.json(0);
    auto action=request.at("action").get<std::string>();
    Json rows;
    if (action=="union") {
        Statement other(db,"SELECT rows FROM study_set WHERE id=?");
        other.bind(1,request.at("other").get<std::string>());
        if (!other.row()) throw Failure(HASU_NOT_FOUND,"unknown second set");
        rows=other.json(0);
    } else rows=request.at("rows");
    require(rows.is_array() && rows.size()<=10000,"invalid membership");
    std::set<int64_t> existing, selected;
    for (const auto &value : current) existing.insert(nonnegative_integer(value));
    Statement read(db,"SELECT deleted FROM question WHERE id=?");
    Json additions=Json::array();
    for (const auto &value : rows) {
        auto key=nonnegative_integer(value);
        require(selected.insert(key).second,"duplicate member");
        if (!existing.contains(key)) {
            read.bind(1,key);
            if (!read.row()) throw Failure(HASU_NOT_FOUND,"unknown question");
            if (read.integer(0) && action!="union") throw Failure(HASU_CONFLICT,"hidden new member");
            read.reset();
            additions.push_back(key);
        }
        progress.report(selected.size(),rows.size());
    }
    if (action=="insert" || action=="union") {
        require(action=="union" || additions.size()==rows.size(),"member exists");
        int at=action=="union" ? static_cast<int>(current.size()) :
            bounded_integer(request.at("position"),0,static_cast<int>(current.size()));
        current.insert(current.begin()+at,additions.begin(),additions.end());
    } else if (action=="remove") {
        require(additions.empty(),"row outside set");
        current.erase(std::remove_if(current.begin(),current.end(),[&](const Json &v) {
            return selected.contains(nonnegative_integer(v));
        }),current.end());
    } else {
        require(action=="replace" || (action=="reorder" && selected==existing),"invalid reorder");
        current=std::move(rows);
    }
    require(current.size()<=10000,"set too large");
    Statement save(db,"UPDATE study_set SET rows=? WHERE id=?");
    save.bind(1,current.dump());
    save.bind(2,id);
    save.row();
    return {{"id",id},{"rows",current},{"token",generation(workspace)+"/"+id}};
}
}
