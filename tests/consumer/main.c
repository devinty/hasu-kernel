#include <hasu_kernel.h>
#include <stdio.h>
#include <string.h>

static int verify(hasu_workspace *workspace, const char *operation, const char *request, const char *expected) {
    char *json = NULL, *error = NULL;
    hasu_status status = hasu_call(workspace, operation, request, NULL, NULL, &json, &error);
    int failed = status != HASU_OK || error || !json ||
        (strcmp(expected, "[]") == 0 ? strcmp(json, expected) != 0 : !strstr(json, expected));
    if (failed) fprintf(stderr, "consumer operation %s failed (%d)\n", operation, (int)status);
    hasu_free(error);
    hasu_free(json);
    return failed;
}

static int guarded_workflow(void);

int main(void) {
    hasu_workspace *workspace = NULL;
    if (hasu_abi_version() != 1 || hasu_open(":memory:", &workspace, NULL) != HASU_OK)
        return 1;
    int failed =
        verify(workspace, "question.list", "{}", "[]") ||
        verify(workspace, "question.page", "{}", "\"items\":[],\"next\":null") ||
        verify(workspace, "question.import", "{\"prompt\":\"Q\",\"type\":\"fill\",\"answer\":\"yes\"}", "\"added\":1") ||
        verify(workspace, "question.browse", "{\"eligible\":true}", "\"row\":1") ||
        verify(workspace, "exam.start", "{\"count\":1}", "\"session\":1") ||
        verify(workspace, "exam.complete", "{\"session\":1,\"responses\":[{\"selection\":[\"YES\"]}]}", "\"points\":1.0") ||
        verify(workspace, "exam.review", "{\"session\":1}", "\"states\":[\"correct\"]") ||
        verify(workspace, "question.export", "{}", "\"answer\":\"yes\"");
    hasu_close(workspace);
    return failed || guarded_workflow();
}

static int guarded_workflow(void) {
    hasu_workspace *db = NULL;
    if (hasu_open("synthetic.sqlite", &db, NULL) != HASU_OK) return 1;
    const char *source = "{\"prompt\":\"Q\",\"type\":\"fill\",\"answer\":\"yes\"}";
    const char *edit = "{\"action\":\"patch\",\"fields\":{\"topic\":\"T\"},\"rows\":[{\"row\":1,\"revision\":1}]}";
    int failed =
        verify(db, "kernel.capabilities", "{}", "\"exam.maximum\":1") ||
        verify(db, "question.inspectImport", source, "\"eligible\":1") ||
        verify(db, "question.import", source, "\"added\":1") ||
        verify(db, "question.summaries", "{}", "\"preview\":\"Q\"") ||
        verify(db, "question.detail", "{\"row\":1}", "\"revision\":1") ||
        verify(db, "question.bulkPreview", edit, "\"conflicts\":0") ||
        verify(db, "question.bulkApply", edit, "\"revision\":2") ||
        verify(db, "study.create", "{\"id\":\"Plan\",\"rows\":[1]}", "\"count\":1") ||
        verify(db, "exam.maximumPreview", "{\"settings\":{}}", "\"available\":true") ||
        verify(db, "exam.maximum", "{\"settings\":{}}", "\"session\":1") ||
        verify(db, "exam.checkpoint", "{\"session\":1,\"revision\":0,\"elapsedMs\":20,\"position\":0,"
               "\"responses\":[{\"selection\":[\"yes\"]}]}", "\"revision\":1") ||
        verify(db, "exam.resume", "{\"session\":1}", "\"elapsedMs\":20") ||
        verify(db, "exam.finish", "{\"session\":1,\"revision\":1}", "\"points\":1.0") ||
        verify(db, "exam.review", "{\"session\":1}", "\"states\":[\"correct\"]") ||
        verify(db, "exam.scoring", "{\"session\":1}", "\"basis\":\"verifiedReplay\"") ||
        verify(db, "learning.recommend", "{\"now\":0}", "insufficientEvidence") ||
        verify(db, "learning.hierarchy", "{\"now\":0}", "\"latestCorrect\":1") ||
        verify(db, "review.due", "{\"now\":0}", "[]") ||
        verify(db, "review.record", "{\"row\":1,\"now\":0,\"rating\":\"Again\"}", "\"due\":600000") ||
        verify(db, "review.due", "{\"now\":600000}", "\"row\":1");
    hasu_close(db);
    if (failed || hasu_open(":memory:", &db, NULL) != HASU_OK) return 1;
    failed = verify(db, "workspace.preflight", "{\"path\":\"synthetic.sqlite\"}", "\"status\":\"Compatible\"") ||
             verify(db, "workspace.inspect", "{\"path\":\"synthetic.sqlite\"}", "\"schema\":4") ||
             verify(db, "workspace.backup", "{\"path\":\"synthetic.sqlite\",\"directory\":\"snapshot\"}",
                    "\"requiresMigration\":false") ||
             verify(db, "workspace.verifyBackup", "{\"path\":\"snapshot/workspace.sqlite\"}", "\"verified\":true") ||
             verify(db, "workspace.restore", "{\"path\":\"snapshot/workspace.sqlite\",\"directory\":\"restored\"}",
                    "\"verified\":true") ||
             verify(db, "workspace.migrate", "{\"path\":\"restored/workspace.sqlite\"}", "\"steps\":[]");
    hasu_close(db);
    if (failed || hasu_open("restored/workspace.sqlite", &db, NULL) != HASU_OK) return 1;
    failed = verify(db, "workspace.health", "{}", "\"healthy\":true") ||
             verify(db, "exam.review", "{\"session\":1}", "\"states\":[\"correct\"]") ||
             verify(db, "study.read", "{\"id\":\"Plan\"}", "\"rows\":[1]") ||
             verify(db, "review.read", "{\"row\":1}", "\"due\":600000") ||
             verify(db, "question.detail", "{\"row\":1}", "\"revision\":2");
    hasu_close(db);
    return failed;
}
