#pragma once
#include "storage.hpp"
#include <map>

namespace hasu {
using Representatives = std::map<int64_t,int64_t>;
Representatives equivalent_rows(sqlite3 *, const Progress &, bool includeDeleted);
Json duplicates(sqlite3 *, const Json &, const Progress &);
}
