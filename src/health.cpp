#include "storage.hpp"
#include <map>
#include <cmath>

namespace hasu {
void check_layout(sqlite3 *,int64_t);
void validate_question(const Json &);

Json health(sqlite3 *db,const Json &request,const Progress &progress) {
    size_t limit=bounded_integer(request.value("limit",Json(100)),1,1000);
    Json findings=Json::array(), counts=Json::object();
    size_t total=0, visited=0;
    auto issue=[&](const char *code,int64_t row) {
        if (++total<=limit) findings.push_back({{"code",code},{"row",row}});
    };
    progress.report(0,0);
    ScanProgress scan(db,progress);
    try {
        Statement meta(db,"SELECT application_id,user_version FROM pragma_application_id,pragma_user_version");
        if (!meta.row()) throw Failure(HASU_STORAGE,"workspace identity unavailable");
        if (meta.integer(0)!=1212240725 || meta.integer(1)!=4) issue("identity",0);
        check_layout(db,4);
        Statement integrity(db,"SELECT integrity_check='ok' FROM pragma_integrity_check");
        while (integrity.row()) if (!integrity.integer(0)) issue("sqlite",0);
        Statement fk(db,"PRAGMA foreign_key_check");
        while (fk.row()) issue("reference",fk.integer(1));
        auto inspect=[&](const char *name,const char *sql,const char *code,auto validate) {
            Statement read(db,sql);
            int64_t count=0;
            while (read.row()) {
                ++count;
                try { validate(read); }
                catch (const Json::exception &) { issue(code,read.integer(0)); }
                catch (const Failure &e) {
                    if (scan.cancelled || e.status==HASU_CANCELLED) throw;
                    issue(code,read.integer(0));
                }
                if (++visited%128==0) progress.report(visited,0);
            }
            counts[name]=count;
            progress.report(visited,0);
        };
        int64_t hidden=0, completed=0;
        std::map<int64_t,int64_t> versions;
        inspect("questions","SELECT id,payload,context,projection,revision,deleted FROM question",
                "projection",[&](Statement &row) {
            auto id=row.integer(0);
            versions[id]=row.integer(4);
            hidden+=row.integer(5)!=0;
            if (id<=0 || row.integer(4)<1 || (row.integer(5)!=0 && row.integer(5)!=1)) issue("identityState",id);
            auto expected=project_question(row.json(1)), context=row.json(2);
            require(context.is_object(),"invalid context");
            for (const auto &[field,value] : context.items())
                if (expected.at(field)=="") expected[field]=value;
            validate_question(expected);
            require(expected==row.json(3),"projection drift");
        });
        counts["deleted"]=hidden;
        std::map<int64_t,int64_t> previous;
        inspect("archives","SELECT question,revision,payload FROM archive ORDER BY question,revision",
                "archive",[&](Statement &row) {
            auto id=row.integer(0);
            require(++previous[id]==row.integer(1) && row.json(2).is_object(),"invalid archive");
        });
        for (auto [id,version] : versions)
            if (version<1 || previous[id]!=version-1) issue("revisionChain",id);
        inspect("sets","SELECT rowid,rows FROM study_set","membership",[&](Statement &row) {
            auto values=row.json(1);
            require(values.is_array() && values.size()<=10000,"invalid set");
            std::set<int64_t> seen;
            for (const auto &v : values) {
                auto id=nonnegative_integer(v);
                require(seen.insert(id).second && versions.contains(id),"membership mismatch");
            }
        });
        inspect("profiles","SELECT rowid,payload FROM profile","profile",[](Statement &row) {
            require(row.json(1).is_object(),"invalid profile");
        });
        inspect("reviews","SELECT question,payload FROM review","schedule",[](Statement &row) {
            auto value=row.json(1);
            nonnegative_integer(value.at("due"));
            bounded_integer(value.at("interval"),0,1000000);
            bounded_integer(value.at("repetitions"),0,1000000);
            auto ease=value.at("ease").get<double>();
            require(ease>=1.3 && ease<=1000,"invalid ease");
        });
        inspect("links","SELECT first,second FROM concept","link",[](Statement &row) {
            require(row.integer(0)<row.integer(1),"invalid link");
        });
        inspect("sessions","SELECT id,snapshot,result,responses,result IS NOT NULL,responses IS NOT NULL,"
                "completion_order,completion_order IS NOT NULL FROM session","snapshot",[&](Statement &row) {
            bool closed=row.integer(4);
            completed+=closed;
            require(closed==bool(row.integer(5)) && closed==bool(row.integer(7)) &&
                    (!closed || row.integer(6)>0),"inconsistent completion");
            auto snapshot=row.json(1);
            check_snapshot(snapshot);
            const auto &ids=snapshot.at("rows"), &items=snapshot.at("items");
            if (snapshot.contains("sourceRevisions"))
                require(snapshot.at("sourceRevisions").is_array() && snapshot.at("sourceRevisions").size()==ids.size(),
                        "invalid provenance");
            for (size_t i=0;i<ids.size();++i) {
                auto id=nonnegative_integer(ids.at(i));
                require(versions.contains(id),"missing snapshot row");
                if (snapshot.contains("sourceRevisions")) {
                    auto revision=nonnegative_integer(snapshot.at("sourceRevisions").at(i));
                    require(revision>0 && revision<=versions.at(id),"invalid snapshot revision");
                }
            }
            auto responses=[&](const Json &values) {
                require(values.is_array() && values.size()==items.size(),"invalid responses");
                for (size_t i=0;i<items.size();++i) validate_response(items.at(i),values.at(i));
            };
            if (snapshot.contains("draft")) {
                const auto &draft=snapshot.at("draft");
                require(nonnegative_integer(draft.at("position"))<items.size() &&
                        nonnegative_integer(draft.at("revision"))>0,"invalid draft");
                nonnegative_integer(draft.at("elapsedMs"));
                responses(draft.at("responses"));
            }
            if (closed) {
                auto result=row.json(2), values=row.json(3);
                nonnegative_integer(result.at("completedAt"));
                check_lengths(result,values,ids);
                responses(values);
            }
        });
        counts["completed"]=completed;
        counts["open"]=counts.at("sessions").get<int64_t>()-completed;
        return {{"application",meta.integer(0)},{"schema",meta.integer(1)},{"counts",counts},
                {"findings",findings},{"total",total},{"truncated",total>limit},{"healthy",total==0}};
    } catch (const Failure &) {
        if (scan.cancelled) throw Failure(HASU_CANCELLED,"health check cancelled");
        throw;
    }
}
}
