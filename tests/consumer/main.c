#include <hasu_kernel.h>
#include <string.h>

int main(void) {
    hasu_workspace *workspace = 0;
    if (hasu_abi_version() != 1 || hasu_open(":memory:", &workspace, 0) != HASU_OK)
        return 1;
    char *json = 0;
    int status = hasu_call(workspace, "question.list", "{}", 0, 0, &json, 0);
    int failed = status != HASU_OK || !json || strcmp(json, "[]");
    hasu_free(json);
    status = hasu_call(workspace, "question.page", "{}", 0, 0, &json, 0);
    failed |= status != HASU_OK || !json || !strstr(json, "\"items\":[]") || !strstr(json, "\"next\":null");
    hasu_free(json);
    hasu_close(workspace);
    return failed;
}
