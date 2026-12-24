#include "engine.hpp"

namespace hasu {
namespace {
struct Contract {
    const char *name;
    bool writes;
};

// Writes on the current handle must acquire BEGIN IMMEDIATE before
// reading any state used to validate the mutation.
constexpr Contract operations[] = {
    {"attempt.history", false},
    {"attempt.page", false},
    {"blueprint.allocate", false},
    {"blueprint.bounded", false},
    {"concept.exact", false},
    {"concept.link", true},
    {"concept.list", false},
    {"exam.checkpoint", true},
    {"exam.complete", true},
    {"exam.draw", true},
    {"exam.drawPreview", false},
    {"exam.finish", true},
    {"exam.maximum", true},
    {"exam.maximumPreview", false},
    {"exam.open", false},
    {"exam.practice", true},
    {"exam.preview", false},
    {"exam.result", false},
    {"exam.resume", false},
    {"exam.review", false},
    {"exam.scoring", false},
    {"exam.start", true},
    {"exam.startPlan", true},
    {"kernel.capabilities", false},
    {"learning.analytics", false},
    {"learning.breakdown", false},
    {"learning.compare", false},
    {"learning.equivalence", false},
    {"learning.evidence", false},
    {"learning.hierarchy", false},
    {"learning.plan", false},
    {"learning.recommend", false},
    {"profile.list", false},
    {"profile.save", true},
    {"question.browse", false},
    {"question.bulkApply", true},
    {"question.bulkPreview", false},
    {"question.bulkUndo", true},
    {"question.delete", true},
    {"question.detail", false},
    {"question.duplicates", false},
    {"question.export", false},
    {"question.facets", false},
    {"question.import", true},
    {"question.inspectImport", false},
    {"question.list", false},
    {"question.page", false},
    {"question.patch", true},
    {"question.preview", false},
    {"question.query", false},
    {"question.restore", true},
    {"question.revise", true},
    {"question.revisions", false},
    {"question.similar", false},
    {"question.summaries", false},
    {"review.due", false},
    {"review.rate", true},
    {"review.read", false},
    {"review.record", true},
    {"review.schedule", false},
    {"review.workload", false},
    {"study.create", true},
    {"study.delete", true},
    {"study.edit", true},
    {"study.get", false},
    {"study.list", false},
    {"study.read", false},
    {"study.remove", true},
    {"study.replace", true},
    {"study.save", true},
    {"study.summary", false},
    {"workspace.backup", false},
    {"workspace.health", false},
    {"workspace.inspect", false},
    {"workspace.summary", false},
    {"workspace.preflight", false},
    {"workspace.verifyBackup", false},
    {"workspace.restore", false},
    {"workspace.migrate", false},
};
}

bool writes_workspace(std::string_view name) {
    for (const auto &operation : operations)
        if (name == operation.name) return operation.writes;
    return false;
}

Json capabilities() {
    Json versions=Json::object();
    for (const auto &operation : operations) versions[operation.name]=1;
    return {{"abi",hasu_abi_version()},{"release",hasu_version()},{"schema",4},
            {"compatibility",{{"minReadable",1},{"maxReadable",4},{"minWritable",4},{"maxWritable",4},
                {"migrationPaths",{{1,2,3,4},{2,3,4},{3,4}}},{"reversible",false},
                {"requiredFlags",Json::array()},{"readOnlyOpen",false},
                {"backup",{"sqlite-online","manifest-v1","integrity","cancel"}},
                {"recovery",{"verify","restore-new-directory","transactional-migration"}}}},
            {"groups",{"kernel","workspace","question","profile","study","blueprint",
                       "exam","attempt","learning","review","concept"}},
            {"features",std::move(versions)},{"formats",{"json","jsonl","csv"}},
            {"types",{"choice","truefalse","fill","numerical","descriptive"}},
            {"selection",{"greedy","adaptive","seeded","maximum-v1","adaptive-v2","daily",
                          "incorrect","blank","unseen","ungraded","firstWrong","latestWrong",
                          "due","lowEvidence","balanced","confidentWrong"}},
            {"limits",{{"page",1000},{"searchBytes",4096},{"exam",10000},{"bulk",2000},
                       {"diagnostics",100},{"inspectionBytes",67108864},{"matchingGroups",128},
                       {"matchingRows",200000},{"matchingEdges",1000000},{"comparisonRows",500000},
                       {"similarityCandidates",4096},{"study",10000},{"healthFindings",1000}}},
            {"optional",{{"streamingImport",false},{"persistentManualGrades",false},
                         {"unicodeFolding",true},{"snapshotRevisionLookup",true}}}};
}
}
