# Kernel public contract

Release 0.1.0-alpha.1 uses ABI 1. Call hasu_abi_version before using the library. The C header defines an opaque workspace and fixed-width status. The version string is borrowed and valid for the life of the loaded library.

hasu_open takes a NUL-terminated UTF-8 filesystem path or :memory:. Close a successfully opened handle once with hasu_close. Null close/free is allowed. Clients serialize calls sharing one handle and ensure no call is in flight during close. Separate handles can run on separate threads. SQLite transactions serialize writers to the same database with a five-second lock wait.

hasu_call takes a case-sensitive name and NUL-terminated UTF-8 request. All operations accept JSON, and question.import additionally accepts JSON Lines and CSV. Use {} for an empty request. The required response pointer and optional error pointer must address distinct variables. Outputs initialize to null. Free successful response JSON and optional failure text using hasu_free from the originating library. The error string can be absent on allocation failure. Branch on the numeric status. The C boundary contains C++ exceptions.

The optional progress callback runs synchronously on the calling thread and receives completed and total work. Zero total means the amount is unknown. Returning nonzero cancels and rolls back changes. Callbacks must return normally, retain their context until the call returns and avoid re-entering the kernel. Import checks before collecting records and during insertion. Listing, export, selection, history, duplicate lookup and analytics check during database reads. See the Phase 1 notes for cancellation granularity.

| Operation | Request and response |
| --- | --- |
| workspace.summary | Returns questionCount and lastResult, which is null until a session completes. |
| question.import | A question object, nested bank, array, JSON Lines or header CSV. Returns an object with added count. A question needs a nonempty prompt. Canonical fields include type, choices, correct, exam, section, topic, scenario, rubric, tolerance, negativeMark and maxMarks. See src/import.cpp for recognized aliases. |
| question.list | Ordered objects with a workspace-local integer row and the original question value. Original IDs and unknown fields survive. |
| question.export | Portable questions collection. Preserves row order, original record values and array ordering. Context wrappers carry inherited labels and scenarios. JSON lexical formatting can change. CSV source cells are recorded as strings. |
| profile.save / profile.list | Validate the supported exam settings before saving under a nonempty string id. Invalid updates preserve the previous profile. List profiles in ID order. Native profiles store exam.start settings. Portable fancy.ai schema 1 profiles project domain/module quotas, bank aliases, response types and marking at exam start. |
| blueprint.allocate | total plus mode. Weighted uses weights. Equal, manual and range use groups. Manual reads quota. Range reads weightRange as two basis-point bounds. Returns ordered counts. Ties go to the earlier group. |
| exam.start | Optional count (default 1), exam, section, topic, types, groups, mode, adaptive and marking. A profile string selects saved settings. Groups may filter section and topic. Native filters use exact labels. Selection follows bank order unless adaptive. An underfilled allocation fails. Returns session ID and learner-facing questions with prompt, type, choices, multiple and available context. |
| exam.complete | session ID and ordered responses, one per item. Returns and persists the result. A second submission conflicts. |
| exam.result | session ID yields completed and, when complete, result. |
| attempt.history | Completed session IDs, results, question row IDs and responses in completion-time order. Completion sequence breaks equal timestamps. Legacy ties use session order. |
| learning.analytics | Graded and correct counts, attempted rows, confidence bins, count of rows with at least two qualifying consecutive successes, and retention evidence from same-row responses at least 24 hours apart. Adaptive ordering prioritizes latest mistakes, unseen questions, then latest correct questions. |
| review.schedule / review.record | Apply SM-2 using rating (Again, Hard, Good or Easy) and now in epoch milliseconds. Schedule accepts previous state. Record uses row ID, reads previous state and persists the next state. Intervals use UTC days. |
| concept.link / concept.list / concept.exact | Link two different workspace row IDs via first and second. List links in row order. Exact lookup returns same-classification groups based on delivered content and answer text, independent of choice order. |

Each response object accepts selection, optional checked, optional grade and optional confidence. Choice and true/false use unique zero-based indices. Numerical and fill responses use one string. Numerical grading uses absolute tolerance and fill grading uses a trimmed Unicode lowercase comparison. Descriptive responses can carry a manual grade of correct or wrong, otherwise a nonblank response is pending. Confidence is Guessing, Unsure or Certain. It has no effect on marks. Unresolved keys are excluded from examinations.

Marking supports correct, wrong as a nonnegative deduction, and blank. With profileScoring, it also supports partial, selectionPenalty and domains. Results include correct, wrong, blank, pending, total, gradable, points, maxPoints, penalty, partialPoints, ordered sections and states, and completedAt in UTC epoch milliseconds.

Accept additive response fields. ABI 1 preserves symbols, statuses, ownership and existing operation semantics. Breaking binary changes require a new ABI and shared-library major. Breaking payload changes require distinct versioned operations or an explicit contract version. Coordinate changes with Desktop before merging and update its dependency pin and integration test.

## Phase 1 Desktop integration

ABI 1, ownership, statuses and existing operation names are unchanged. Older kernels return HASU_NOT_FOUND for an unknown operation. Coordinate the Desktop dependency pin and integration tests before merging. Opening a schema 1 or 2 workspace upgrades it in place to schema 3 in one transaction. Older kernels reject schema 3. Back up closed workspaces before upgrading if downgrade is needed.

| Operation | Request and response |
| --- | --- |
| question.page | An object with optional limit (1–1000, default 100), after (exclusive row cursor, initially 0), exam, section, topic, type and search. Returns items in ascending row order and next (last returned row if more exist, otherwise null). Each item contains row, revision, question and context. |
| question.revise | Supply row, expected revision and a complete replacement question object. Returns row and incremented revision. Stale revisions return HASU_CONFLICT. Unknown rows return HASU_NOT_FOUND. |
| question.revisions | Supply row. Returns an ascending array of revision and question objects, including the current value. Unknown rows return HASU_NOT_FOUND. |

For example, call question.page with `{"section":"A","search":"cell","limit":50}`. Repeat with the same filters and the returned next value as after until next is null. Calls have separate read snapshots. Refresh after edits. Filters combine with AND and match exact projected labels and canonical types, including inherited labels. Search is a literal prompt prefix with SQLite LIKE semantics (ASCII case insensitive, other characters case sensitive). Percent, underscore and exclamation mark are literal. Leading whitespace matters.

Revisions start at 1. Copy the entire question from the page, preserve unknown fields, change the desired values and send it with row and revision. The kernel rejects changes to top-level id and uid. Inherited context stays attached to the row. Explicit values take precedence. Existing session snapshots, answers, review schedules and learning evidence remain associated with their original rows. Question export includes only current values and context. It is not a complete workspace backup.

Callbacks may repeat the same counts while parsing or executing SQL. Import with a callback counts records before insertion. Selection and paging may report unknown totals. Cancellation during completion rolls back both session and learning updates. A blocking lock wait, a large individual record, scoring and final response copying can delay cancellation. Workspace opening and schema upgrades have no callback.
