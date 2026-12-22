#pragma once
#include "storage.hpp"
#include <map>

namespace hasu {
using Representatives = std::map<int64_t,int64_t>;
Representatives equivalent_rows(sqlite3 *, const Progress &, bool includeDeleted);
Json duplicates(sqlite3 *, const Json &, const Progress &);

struct History {
    int64_t presented = 0, graded = 0, failures = 0, blanks = 0, last = 0;
    bool firstWrong = false, latestWrong = false, confidentWrong = false;
};
using Histories = std::map<int64_t,History>;
Histories histories(sqlite3 *, const Progress &);
std::set<int64_t> members(sqlite3 *, const Json &);
Json query(hasu_workspace &, const Json &, const Progress &);
Json summary(int64_t, int64_t, const Json &, bool);
Json guarded_review(hasu_workspace &,const Json &,const Progress &,bool);
Json set_summary(sqlite3 *,const Json &,const Progress &);
Json set_edit(hasu_workspace &,const Json &,const Progress &);
Json planning(hasu_workspace &,const Json &,const Progress &,bool);
Json start_plan(hasu_workspace &,const Json &,const Progress &);
Json scoring(sqlite3 *,const Json &,const Progress &);
Json hierarchy(sqlite3 *,const Json &,const Progress &,bool collapse=false);
Json compare(sqlite3 *,const Json &,const Progress &);
Json similar(sqlite3 *,const Json &,const Progress &);
}
