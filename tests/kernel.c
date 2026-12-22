#include "hasu_kernel.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Static_assert(sizeof(hasu_status) == 4, "ABI 1 status size");
_Static_assert(HASU_OK == 0 && HASU_INVALID == 1 && HASU_STORAGE == 2 && HASU_CANCELLED == 3 &&
               HASU_NOT_FOUND == 4 && HASU_INTERNAL == 5 && HASU_CONFLICT == 6, "ABI 1 status numbers");

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "line %d: %s\n", __LINE__, #test); exit(1); } } while (0)

static char *call(hasu_workspace *db, const char *operation, const char *input) {
    char *output = NULL, *error = NULL;
    hasu_status status = hasu_call(db, operation, input, NULL, NULL, &output, &error);
    if (status != HASU_OK)
        fprintf(stderr, "%s failed (%d): %s\n", operation, status, error ? error : "");
    CHECK(status == HASU_OK && output && !error);
    return output;
}

static void contains(hasu_workspace *db, const char *operation, const char *input, const char *expected) {
    char *output = call(db, operation, input);
    if (!strstr(output, expected))
        fprintf(stderr, "expected %s in %s\n", expected, output);
    CHECK(strstr(output, expected));
    hasu_free(output);
}

static int32_t cancel_after_one(void *context, uint64_t done, uint64_t total) {
    (void) context;
    return total > 1 && done == 1;
}

int main(void) {
    const char *path = "hasu-kernel-contract-test.sqlite";
    remove(path);
    hasu_workspace *db = NULL;
    char *error = NULL, *output = NULL;
    CHECK(hasu_abi_version() == 1 && strcmp(hasu_version(), "0.1.0-alpha.1") == 0);
    CHECK(hasu_open(path, &db, &error) == HASU_OK && db && !error);
    contains(db, "question.list", "{}", "[]");
    contains(db, "profile.list", "{}", "[]");
    const char *fixture = "{\"exam\":\"Independent\",\"questions\":["
        "{\"uid\":\"repeated\",\"section\":\"A\",\"prompt\":\"  Ordered  \","
        "\"choices\":[\"one\",\"two\",\"three\"],\"correct\":[2,0],\"explanation\":\" Keep  spacing \","
        "\"metadata\":{\"unknown\":true},\"maxMarks\":4},"
        "{\"uid\":\"repeated\",\"section\":\"A\",\"prompt\":\"Boolean\",\"type\":\"true_false\",\"answer\":true},"
        "{\"section\":\"B\",\"prompt\":\"Numeric\",\"type\":\"numerical\",\"correct\":[3],\"tolerance\":0.1},"
        "{\"section\":\"B\",\"question\":\"Fill\",\"type\":\"fill\",\"answer\":\"ÄBC\"},"
        "{\"section\":\"B\",\"prompt\":\"Describe\",\"type\":\"descriptive\",\"rubric\":\"Review manually\"}]}";
    CHECK(hasu_call(db, "question.import", fixture, cancel_after_one, NULL, &output, &error) == HASU_CANCELLED);
    CHECK(!output && error);
    hasu_free(error);
    contains(db, "question.list", "{}", "[]");
    contains(db, "question.import", fixture, "\"added\":5");
    char *exported = call(db, "question.export", "{}");
    CHECK(strstr(exported, "\"correct\":[2,0]") && strstr(exported, "\"prompt\":\"  Ordered  \""));
    CHECK(strstr(exported, "\"explanation\":\" Keep  spacing \"") && strstr(exported, "\"unknown\":true"));
    hasu_workspace *copy = NULL;
    CHECK(hasu_open(":memory:", &copy, NULL) == HASU_OK);
    contains(copy, "question.import", exported, "\"added\":5");
    char *roundtrip = call(copy, "question.export", "{}");
    CHECK(strcmp(roundtrip, exported) == 0);
    hasu_free(exported);
    hasu_free(roundtrip);
    hasu_close(copy);

    contains(db, "blueprint.allocate", "{\"weights\":[10,10,10],\"total\":5}", "[2,2,1]");
    contains(db, "blueprint.allocate",
             "{\"mode\":\"range\",\"groups\":[{\"weightRange\":[2000,6000]},{\"weightRange\":[3000,8000]}],\"total\":7}", "[3,4]");
    contains(db, "exam.start",
             "{\"exam\":\"Independent\",\"count\":5,\"mode\":\"weighted\",\"groups\":["
             "{\"section\":\"A\",\"weight\":4000},{\"section\":\"B\",\"weight\":6000}],"
             "\"marking\":{\"profileScoring\":true,\"partial\":true,\"selectionPenalty\":0.25}}",
             "\"session\":1");
    contains(db, "exam.complete",
             "{\"session\":1,\"responses\":[{\"selection\":[0,1]}, {\"selection\":[0],\"confidence\":\"Certain\"},"
             "{\"selection\":[\"3.05\"]},{\"selection\":[\" äbc \"]},{\"selection\":[\"response\"]}]}",
             "\"points\":4.75");
    contains(db, "learning.analytics", "{}", "\"Certain\":{\"graded\":1,\"correct\":1}");
    CHECK(hasu_call(db, "exam.complete", "{\"session\":1,\"responses\":[]}", NULL, NULL, &output, &error) == HASU_CONFLICT);
    hasu_free(error);
    contains(db, "review.record", "{\"row\":1,\"rating\":\"Again\",\"now\":0}", "\"due\":600000");
    contains(db, "concept.link", "{\"first\":2,\"second\":1}", "\"linked\":true");
    contains(db, "concept.list", "{}", "[[1,2]]");
    contains(db, "question.import", "{\"prompt\":\"Line 1\"}\n{\"prompt\":\"Line 2\"}", "\"added\":2");
    contains(db, "question.import", "Prompt,Type,Answer\n\"Text, case\",fill,label\n", "\"added\":1");
    contains(db, "question.import",
             "{\"exam\":\"Independent\",\"section\":\"A\",\"prompt\":\"  Ordered  \","
             "\"choices\":[\"three\",\"one\",\"two\"],\"correct\":[0,1]}",
             "\"added\":1");
    contains(db, "concept.exact", "{}", "[[1,9]]");
    const char *profile = "{\"format\":\"fancy.ai-exam-profile\",\"schemaVersion\":1,\"id\":\"custom\","
        "\"count\":1,\"bankExam\":\"Independent\",\"domainMode\":\"equal\",\"types\":[\"fill\"],"
        "\"marking\":{\"correct\":2},\"domains\":[{\"name\":\"B\",\"moduleMode\":\"off\"}]}";
    contains(db, "profile.save", profile, "\"id\":\"custom\"");
    contains(db, "exam.start", "{\"profile\":\"custom\"}", "\"prompt\":\"Fill\"");
    contains(db, "exam.complete", "{\"session\":2,\"responses\":[{\"selection\":[\"Äbc\"]}]}", "\"points\":2");
    hasu_close(db);
    CHECK(hasu_open(path, &db, &error) == HASU_OK);
    contains(db, "exam.result", "{\"session\":1}", "\"pending\":1");
    contains(db, "attempt.history", "{}", "\"points\":4.75");
    hasu_close(db);
    CHECK(remove(path) == 0);
    return 0;
}
