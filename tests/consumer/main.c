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
    return failed;
}
