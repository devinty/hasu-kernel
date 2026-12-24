# Kernel public contract

Release 0.1.0-alpha.1 uses ABI 1. Call hasu_abi_version before using the library. The C header defines an opaque workspace and fixed-width status. The version string is borrowed and valid for the life of the loaded library.

hasu_open takes a NUL-terminated UTF-8 filesystem path or :memory:. Close a successfully opened handle once with hasu_close. Null close/free is allowed. Clients serialize calls sharing one handle and ensure no call is in flight during close. Separate handles can run on separate threads. SQLite transactions serialize writers to the same database with a five-second lock wait.

hasu_call takes a case-sensitive name and NUL-terminated UTF-8 request. All operations accept JSON. Question operations question.import, question.preview and question.inspectImport also accept JSON Lines and CSV. Use {} for an empty request. The required response pointer and optional error pointer must address distinct variables. Outputs initialize to null. Free successful response JSON and optional failure text using hasu_free from the originating library. The error string can be absent on allocation failure. Branch on the numeric status. The C boundary contains C++ exceptions. Diagnostic text is for troubleshooting and can change. JSON library errors are mapped to bounded messages without echoing request tokens. A failure never transfers a successful response. Do not log private records.

Handles are owned by callers. There is no internal worker queue or asynchronous close. A consumer can run a call on its own worker and let the callback read a thread-safe stop flag. Wait for return, release callback state and close only after the last call. Never destroy the handle from another thread during a call. No callbacks occur after return. The return status is the sole completion notification. Calling a function on a freed pointer is unsupported.

The optional progress callback runs synchronously on the calling thread and receives completed and total work. Zero total means the amount is unknown. Returning nonzero cancels and rolls back changes. Callbacks must return normally, retain their context until the call returns and avoid re-entering the kernel. Import and preview poll before parsing, between groups of parser events, during collection and per record. Listing, export, selection, history, duplicate lookup and analytics check during database reads. A single token, scoring, lock waits and final result copying can delay cancellation. Some callbacks execute inside SQLite transactions. Do not wait on another workspace operation from a callback.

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

## Source and assessment integrity

- Record preservation is semantic. JSON object names, string contents,
  unknown record fields, arrays, dictionary order and supported inherited
  context survive normal export and re-import. Formatting, escape spelling,
  numeric spelling, wrappers outside the supported context, CSV dialect and
  original file bytes do not. Source IDs are data. Duplicate IDs and records
  can coexist. Rows are local database identities, independent of page indices.
  Session answers align by snapshot position. Re-import allocates new rows.
- JSON integers in documents must fit signed 64-bit for negative values
  or unsigned 64-bit for nonnegative values. Use strings for larger IDs.
  Overflowing integer tokens now fail atomically instead of rounding to
  floating point. Decimal and exponent values have finite double precision.
  Parser depth limits still apply. There is no guarantee that arbitrary
  input sizes fit RAM, SQLite limits or a single C response. Invalid documents, missing prompts on records, unsupported types and negative numeric tolerances abort the full import. Valid incomplete questions with missing keys are retained. The API has no partial-import mode.
- Explicit index aliases take zero-based integers or decimal index strings.
  Resolution tries index aliases, correct, answer aliases and answer-text
  aliases in that order. Missing, null, blank and empty-array candidates
  can fall through. A populated unresolved key blocks fallback to another
  family or option flags. Full option literals take precedence over splitting
  lists. Empty list components and ambiguous matches stay unresolved.
  Repeated resolved key indices collapse. Duplicate selections are invalid.
- Choice and true/false require a nonempty resolved key referencing nonempty
  option text. Fill needs nonblank alternatives. Mixed malformed alternatives
  and a supplied nonnumeric numerical tolerance make a new projection
  ineligible. A negative numeric tolerance fails validation. Numerical keys
  must parse to finite numbers. Descriptive questions require no key. Missing
  classification alone does not exclude a question. Use question.preview
  for unresolved import positions and the optional [stored eligibility
  filter](REFINEMENT.md#eligibility-filter) for persisted items.
- These projection changes apply at import or revision. Existing projections
  are not regenerated. The nonblank fill eligibility check also applies
  when selecting existing items. An old projection created by alias fallback
  can still differ from a fresh import. Review and explicitly revise suspect
  records. Open and completed snapshots keep their keys.
- Choice equality compares the full index set. Order is ignored. Numerical
  answers use absolute tolerance, default 0.000001. Zero compares parsed
  doubles exactly. Fill trims Unicode whitespace and BOM and lowercases
  with ICU root locale, without canonical normalization. This is separate
  from browse case folding. Descriptive answers with text and no recognized
  manual grade remain pending. Checked empty responses count as wrong.
- Scoring uses raw double values without percentage conversion or display
  rounding. Wrong deductions are positive amounts. Item negativeMark can
  override the general deduction. Profile scoring enables domain rules,
  positive item maxMarks and opt-in multi-answer partial credit. Partial
  credit remains a wrong state and adds max(0, available × hits / key size
  − extra selections × selectionPenalty). Pending and blank descriptive
  answers are excluded from gradable and maxPoints. A zero score is valid.
  For accuracy and coverage denominators see [evidence](REFINEMENT.md#evidence-and-workload).

## Integration candidate clarifications

- Use unique JSON object keys. The parser limits nesting depth to 256,
  with a separate limit of 128 levels for question collections. Invalid
  requests return HASU_INVALID. Malformed stored JSON and inconsistent
  attempt array lengths return HASU_STORAGE.
- Session and row identifiers and review timestamps must be nonnegative
  integers within signed 64-bit range. Review timestamps are capped at
  253402300799999. Repetition and interval counters saturate at 1000000
  and ease at 1000 so the output can be reused as previous state.
- A positive allocation needs positive total weight. Typed responses
  containing only whitespace follow empty-selection rules. An empty
  selection is blank unless checked is true, in which case it is wrong.
  Supply checked as a boolean. Numerical answers use a decimal point
  independent of the process locale. A score outside finite double range
  fails completion and leaves the session open.
- Selection reports rows scanned against bank size and can finish early.
  Use the return status to determine completion. No final callback at
  100 percent is guaranteed.

The C header, status numbers, memory ownership, operation names and JSON
response shapes are unchanged. Existing results are never rescored.
Desktop should exercise these validation and progress cases before merging.

## Desktop workflow candidate

These operations extend ABI 1. Existing symbols, ownership, statuses and operation
shapes are unchanged. See [Desktop handoff and audit](ROADMAP.md). **Back up
closed workspaces before opening them.** Opening schemas 1, 2 or the development
schema 3 migrates them to schema 4 in one transaction. Older binaries reject
schema 4. Restore a backup to downgrade. A question export omits deleted rows,
revisions, sets, schedules, sessions and links.

Use JSON objects and workspace row numbers throughout. Preserve integer
precision across the worker boundary. Missing required fields and bad input
types return HASU_INVALID. Unknown operations and missing requested records
return HASU_NOT_FOUND. New paged reads accept limit 1–1000 (default 100).
Callbacks can report zero total. SQL filtering can delay cancellation until
another matching row. Each call sees a separate snapshot.

### Bank browser and editing

- `question.page` accepts `{"section":"A","search":"cell","limit":50}`.
  Returns `{"items":[{"row":7,"revision":1,"question":{…},"context":{…}}],"next":7}`
  when more rows exist. Pass next as exclusive after (default 0) with the same
  filters until next is null. Restart after changes. Ordering is ascending row.
  Exact projected exam, section, topic, canonical type and study (saved set ID)
  combine with AND. An unknown set matches nothing. Search is a literal prompt
  prefix, up to 4096 UTF-8 bytes without NUL. SQLite LIKE folds ASCII case only.
  Percent, underscore and exclamation mark are literal. Set contains to true for
  substring search, which may scan the bank. Deleted defaults to false. Use
  `{"deleted":true}` for the trash only.
- `question.revise` takes row, revision and a complete replacement question.
  Copy the original object, including unknown fields and dictionary order.
  Keep id and uid unchanged. Edit the source aliases in place. Inherited context
  stays attached, with explicit nonempty values taking precedence. Import
  validation applies, so an unresolved key can still exclude a row from exams.
- `question.delete` and `question.restore` take `{"row":7,"revision":2}`.
  All three writes return row and the new revision. Each increments the
  revision, including visibility changes. On HASU_CONFLICT refresh and let
  the user reconcile stale edits or visibility changes. Never silently retry.
  `question.revisions` takes row and returns ascending {revision, question}
  entries including the current one. Visibility changes can repeat payloads.
  To undo an edit, resubmit an old value against the current revision.
- Deletion hides a row from active lists, counts, export, selection, duplicate
  groups, links and due queues. It blocks new links, edits and review ratings.
  Restoration reuses the row, links and schedule. Existing sessions, evidence
  and set membership survive edits and deletion. This is reversible removal
  and retains the full content on disk.

### Ordered study sets and practice

| Operation | Request | Response |
| --- | --- | --- |
| study.save | `{"id":"Revision","rows":[9,2]}` | `{"id":"Revision","count":2}` |
| study.list | `{}` | Array of id and count objects in ID order |
| study.get | `{"id":"Revision"}` | id and ordered rows |
| study.delete | `{"id":"Revision"}` | id only. Questions survive |
| exam.practice | `{"rows":[9,2],"marking":{"wrong":0.25}}` | Same session and learner questions as exam.start |

Saving replaces membership atomically by nonblank string ID. Empty sets are
allowed. Both save and practice accept up to 10,000 distinct active rows.
Practice requires at least one, uses current projections in supplied order,
and accepts optional native marking. Use exam.start for profiles, quotas or
adaptive selection. Pass study.get output directly to exam.practice. A deleted
member or ineligible practice item conflicts without creating a partial exam.
Use question.page with study and deleted to resolve missing members. Counts
include hidden members. Concurrent set saves use last writer wins.

### Results and review

- `attempt.page` returns items of {session, order, result}, newest completion
  sequence first. Pass next as exclusive before until null. This order can
  differ from attempt.history after a clock change. No snapshots or responses
  are loaded. Use small limits for long exams because results include states.
- `exam.review` takes session and returns session, rows, questions, responses
  and result. An open session returns HASU_CONFLICT. Align all arrays by
  index with result.states. Questions are the original scoring projections
  including keys, independent of current bank content. Arbitrary source fields
  such as explanation may be absent. For retry, select wrong or blank rows
  and submit them to exam.practice. Never derive old scores from current keys.
- `learning.breakdown` takes by (exam, section, topic or type) and optional
  inclusive from and exclusive until UTC epoch milliseconds. Returns an array
  of {label, total, graded, correct} sorted by label using snapshot labels.
  Empty labels group together. Total counts every presentation, graded counts
  correct and wrong. Show accuracy only when graded is positive.
- `review.due` takes now in UTC epoch milliseconds and optional limit. Returns
  an array of {row, schedule, question} with learner-facing content ordered
  by due then row, including due equal to now. Only previously recorded rows
  appear. Use exam.practice for eligible rows, then exam.review for feedback.
  Call review.record for each explicit learner rating and refresh the queue.
  Reading or completing an exam never advances a schedule.

See [engine refinements](REFINEMENT.md) for separate integration guidance and opt-in operations.

## Feature negotiation

Call `kernel.capabilities` with `{}` on any open handle. Non-objects are
invalid. This constant read has no progress callbacks. Example response

```json
{"abi":1,"release":"0.1.0-alpha.1","schema":4,"compatibility":{"minReadable":1,"maxReadable":4,"minWritable":4,"maxWritable":4,"migrationPaths":[[1,2,3,4],[2,3,4],[3,4]],"reversible":false,"requiredFlags":[],"readOnlyOpen":false,"backup":["sqlite-online","manifest-v1","integrity","cancel"],"recovery":["verify","restore-new-directory","transactional-migration"]},"groups":["kernel","workspace","question","profile","study","blueprint","exam","attempt","learning","review","concept"],"features":{"attempt.history":1,"attempt.page":1,"blueprint.allocate":1,"blueprint.bounded":1,"concept.exact":1,"concept.link":1,"concept.list":1,"exam.checkpoint":1,"exam.complete":1,"exam.draw":1,"exam.drawPreview":1,"exam.finish":1,"exam.maximum":1,"exam.maximumPreview":1,"exam.open":1,"exam.practice":1,"exam.preview":1,"exam.result":1,"exam.resume":1,"exam.review":1,"exam.scoring":1,"exam.start":1,"exam.startPlan":1,"kernel.capabilities":1,"learning.analytics":1,"learning.breakdown":1,"learning.compare":1,"learning.equivalence":1,"learning.evidence":1,"learning.hierarchy":1,"learning.plan":1,"learning.recommend":1,"profile.list":1,"profile.save":1,"question.browse":1,"question.bulkApply":1,"question.bulkPreview":1,"question.bulkUndo":1,"question.delete":1,"question.detail":1,"question.duplicates":1,"question.export":1,"question.facets":1,"question.import":1,"question.inspectImport":1,"question.list":1,"question.page":1,"question.patch":1,"question.preview":1,"question.query":1,"question.restore":1,"question.revise":1,"question.revisions":1,"question.similar":1,"question.summaries":1,"review.due":1,"review.rate":1,"review.read":1,"review.record":1,"review.schedule":1,"review.workload":1,"study.create":1,"study.delete":1,"study.edit":1,"study.get":1,"study.list":1,"study.read":1,"study.remove":1,"study.replace":1,"study.save":1,"study.summary":1,"workspace.backup":1,"workspace.health":1,"workspace.inspect":1,"workspace.summary":1,"workspace.preflight":1,"workspace.verifyBackup":1,"workspace.restore":1,"workspace.migrate":1},"formats":["json","jsonl","csv"],"types":["choice","truefalse","fill","numerical","descriptive"],"selection":["greedy","adaptive","seeded","maximum-v1","adaptive-v2","daily","incorrect","blank","unseen","ungraded","firstWrong","latestWrong","due","lowEvidence","balanced","confidentWrong"],"limits":{"page":1000,"searchBytes":4096,"exam":10000,"bulk":2000,"diagnostics":100,"inspectionBytes":67108864,"matchingGroups":128,"matchingRows":200000,"matchingEdges":1000000,"comparisonRows":500000,"similarityCandidates":4096,"study":10000,"healthFindings":1000},"optional":{"streamingImport":false,"persistentManualGrades":false,"unicodeFolding":true,"snapshotRevisionLookup":true}}
```

Features map operation names to supported contract versions for negotiation.
Version 1 denotes the initial documented behavior. The registry lists every supported operation.
[Wire examples](examples.jsonl) include a complete request and response for each.
Run tests/examples.py against a shared library to check the examples.
They follow one synthetic workspace in sequence. Reacquire tokens on
your own handle. Timestamps and tokens vary between runs. Groups are namespaces. Selection
names include the exam policies and the practice selectors documented below.
Limits are inclusive maxima. Older builds can reject discovery with NOT_FOUND.

### Compact bank reads

`question.summaries` accepts the question.browse filters and limits, in
ascending row order only. Pass next as after together with the opaque
token on the same handle, keeping all filters unchanged. Stop at null.
A stale generation or changed continuation conflicts. Tokens include
filter values and must be kept private. They prevent accidental reuse,
not deliberate modification. Preview is a prefix of at most 160 UTF-8
bytes ending on a code point boundary. Graphemes may span that boundary.
Classification strings remain full length. Example for `{"limit":1}`

```json
{"items":[{"row":1,"revision":1,"preview":"Q","promptBytes":1,"truncated":false,"type":"fill","exam":"","section":"","topic":"","optionCount":0,"eligible":true,"deleted":false}],"next":null,"token":"1/1/1/summaries/{}/null"}
```

`question.detail` takes `{"row":1}` and includes hidden rows. Missing
identities return NOT_FOUND. Both reads support cancellation through the
normal synchronous callback. Example detail

```json
{"row":1,"revision":1,"question":{"prompt":"Q","type":"fill","answer":"a"},"context":{},"deleted":false}
```

### Inspect a raw import

`question.inspectImport` takes the import document directly, for example
`{"exam":"E","section":"S","topic":"T","type":"fill","prompt":"Q","answer":"a"}`.

```json
{"total":1,"eligible":1,"unresolved":0,"unresolvedIndices":[],"format":"json","diagnostics":[],"diagnosticCount":0,"errors":0,"truncated":false}
```

This cancellable dry run returns OK even for document errors. Check errors
before importing. A document failure returns null counts and may leave
format unknown. Unresolved includes invalid rows, indices sample up to
100 valid but ineligible rows. Findings are capped at 100, for example
`{"code":"missingClassification","index":0,"path":[],"field":"topic","severity":"warning"}`.
Index is zero-based discovery order or null at document scope.
Errors include invalidDocument, missingPrompt, inputLimit (64 MiB),
unsupportedType and invalidTolerance. Warnings include missingClassification,
duplicateLabel, duplicateOptionId, ambiguousAnswer, invalidMarking, multipleAnswerFields, unparsedTolerance, unresolvedKey,
invalidAnswer, invalidNumber, duplicateId (literal id), duplicateProjection
(ordered serialized projection including classification) and comparisonLimit
(16 MiB comparison key budget including estimated overhead). Parser and
projection allocations are additional. Alias warnings cover common spellings
only. Detection is advisory and cannot prove equivalence or recover all
malformed records. Legacy preview and atomic import remain unchanged.

### Atomic edits

Send the same explicit selection to `question.bulkPreview` then
`question.bulkApply`. Example request against the detail above

```json
{"action":"patch","fields":{"section":"B"},"rows":[{"row":1,"revision":1}]}
```

Preview and apply responses respectively

```json
{"selected":1,"affected":1,"items":[{"row":1,"revision":1,"before":{"section":null},"noop":false,"eligible":true}],"conflicts":0,"fields":{"section":"B"}}
```
```json
{"selected":1,"affected":1,"undo":{"action":"previous","rows":[{"row":1,"revision":2}]}}
```

Pass the undo object directly to `question.bulkUndo`, for example
`{"action":"previous","rows":[{"row":1,"revision":2}]}` returns
`{"selected":1,"affected":1}`. This explicitly restores the previous
archived payload as a new revision. Descriptors are caller-owned, scoped
by the caller to the original workspace, and are not authenticated batch
records. Delete and restore use actions delete and restore without fields,
and undo each other. Preview before values are literal source fields.
Classification changes require nonempty exam, section or topic strings
that take effect under alias precedence. Replace existing tags with a
string array. Scoring eligibility stays unchanged. No-op rows retain
their revision and are omitted from undo. Empty changes omit undo.
Use 1–2000 distinct rows and at most 4096 serialized field bytes.
Preview item budget is 8 MiB. Invalid shapes return INVALID. Missing,
stale or incompatible rows yield preview conflict codes and abort writes
with CONFLICT. Progress runs before work and after each row. Cancellation
through the final row rolls back the entire transaction.

### Maximum feasible allocation

`exam.maximumPreview` and `exam.maximum` take the same request.
For example, on two eligible fill rows with prompts P and Q, in
sections A and B respectively, send

```json
{"settings":{"count":2,"mode":"manual","groups":[{"quota":1},{"section":"A","quota":1}]}}
```

Preview then start responses

```json
{"requested":2,"maximum":2,"shortfall":0,"available":true,"overlap":1,"groups":[{"requested":1,"filled":1,"pool":2},{"requested":1,"filled":1,"pool":1}]}
```
```json
{"session":1,"questions":[{"prompt":"Q","type":"fill","choices":[],"multiple":false,"scenario":"","exam":"","section":"B","topic":""},{"prompt":"P","type":"fill","choices":[],"multiple":false,"scenario":"","exam":"","section":"A","topic":""}]}
```

Policy maximum-v1 applies exam.start settings except adaptive ordering.
Optional top-level seed (0 through INT64_MAX) enables the exam.draw
permutation and optional excludeSeen. Otherwise candidates follow row
order. Group filters match section and topic under global settings.
Pools include zero-quota group matches. Overlap counts rows matching
multiple groups. Dinic traversal uses group input order and candidate
order, with output grouped in that order. No cost optimization.
Limits are 128 groups, 200000 matching rows and 1000000 memberships
(INVALID). Discovery and matching are cancellable. Preview reserves
nothing. Start solves again and returns CONFLICT on insufficiency.
Legacy greedy calls remain unchanged.

### Hierarchical evidence

Call `learning.hierarchy` with `{"now":0}` for topic paths. Empty response

```json
{"by":"topic","total":{"sessions":0,"presentations":0,"correct":0,"wrong":0,"blank":0,"pending":0,"graded":0,"uniquePresented":0,"uniqueGraded":0,"firstCorrect":0,"latestCorrect":0,"improved":0,"declined":0,"repeatGrades":0,"accuracy":null,"firstAccuracy":null,"latestAccuracy":null,"current":{"active":0,"eligible":0,"due":0,"graded":0}},"groups":[]}
```

Required now is UTC milliseconds through 253402300799999. Optional from
(inclusive, default 0) and until (exclusive, default INT64_MAX) select
completion timestamps. Require from < until. First and latest grades use
persisted completion order in that window. Only correct and wrong count
as grades. Improved and declined compare first with latest per row.
Accuracy divides correct by graded. First and latest divide respective
correct counts by uniqueGraded. Undefined ratios are null.
Optional by is exam, section, topic or type. Each group contains path
(an array through that hierarchy level or a single response type) and
evidence (same fields as total). Historical paths come from snapshots.
Current counts use active rows under today's path, including due at or
before now regardless of eligibility. Current graded counts the intersection
with rows graded under that path. Sessions and rows can span groups,
so use total for deduplicated counts. Cancellation polls during session,
bank and group iteration. Memory grows with distinct path/row pairs.

Inspection paths are zero-based child ordinals through arrays and ordered
objects, starting at [] for the parsed root. JSON Lines and CSV are parsed
as arrays. Object ordinals keep potentially sensitive keys private.
invalidRecord identifies non-object records, missingPrompt includes
leaves with options but no prompt and invalidContext warns on unsupported
structured parent labels. An inspection also stops at 200000 rows,
64 MiB cumulative inherited contexts or 2000000 occurrences of comma,
colon, opening brace/bracket and newline combined (even inside strings).
These conservative dry-run limits leave normal import unchanged.

## Duplicate analysis

question.duplicates takes optional category (default delivered), after
(default 0) and limit (1–1000, default 100). Active rows only. Reissue
after edits. Ordered maps compare complete serialized keys in O(n log n)
comparisons. Up to 500000 rows and 128 MiB of distinct comparison text.
ExternalId (wire spelling externalId) compares literal id values except null and the empty string
with their JSON types. Source (source) compares ordered preserved records,
excluding wrapper context. Neither proves equivalent grading.
Delivered compares eligible projections with exact prompt, scenario,
canonical response type, classification, rubric, marks, numerical
tolerance, sorted choices and sorted answers resolved to choice text.
Typed answers retain exact spelling. Duplicate choice labels are excluded.
Conflict compares the same visible prompt, scenario, type and options
with different resolved keys regardless of classification or marks.
A conflict is a review candidate. Nothing is merged or deleted.

learning.equivalence accepts learning.hierarchy inputs. Its
current-delivered-v1 policy assigns each row to the smallest current
equivalent row ID including tombstones. Unmatched rows keep their ID.
Historical positions are processed in completion then item order.
Current coverage counts active groups once and due if any member is due.
Historical paths are retained. Current regrouping can change after edits,
so this is retrospective analysis. Default row evidence is unchanged.

## Advanced authoring query

question.query returns the question.summaries shape. All fields are optional.
Use limit, after and token as for summaries. Unknown fields are invalid.
Filters combine by AND. Each of exam, section, topic and type accepts
a string or up to 256 alternatives (empty matches nothing). Other filters
include study (set name), id (exact serialized source id), deleted (default
false), eligible, unresolved (inverse eligibility), missing (any blank
classification), duplicate (active delivered groups), attempted (presented
in a completed session), graded, first and latest (correct or wrong),
confidentWrong (latest graded wrong with Certain confidence) and due
(requires now in UTC ms, inclusive). History uses completion order.
Search uses the same literal ICU fold as browse, with optional contains
and scope prompt (default), choices, explanation or all. No normalization.
Sort is row (default), reverse, classification (exam/section/topic),
prompt (UTF-8 bytes), recent (newest completed presentation first) or
due (earliest first, unscheduled last). Ties use ascending row. Row modes
seek directly. Other modes scan matches with a bounded ordered page and
reconstruct the pivot by ID. Limit serialized filters to 64 KiB and retained
order labels to 16 MiB. Tokens include filters, so keep them private.

## Review and organization guards

review.read requires row. review.rate additionally requires the token
from that read and the normal rating and now values. Both return row,
schedule (null if unrated) and token. Tokens are row and handle specific.
Reopening, writes and even rolled-back writes may require a fresh read.
A stale token or hidden row conflicts. A missing row returns NOT_FOUND.
The final callback is before commit. Explicit client timestamps can
regress as in review.record. No automatic exam rating is performed.

study.edit requires id, study.read token and action. Insert (insert) takes
rows and zero-based position. Remove (remove) takes current rows to drop.
Reorder requires a permutation, replace takes the full new order and
union appends missing members of other in their original order. Action
identifiers are lowercase. Union preserves hidden references. Existing
hidden members can stay or be explicitly removed. No operation deletes
questions. Duplicate rows and results over 10000 members are invalid.
Returns the updated study.read shape. study.summary requires id and now.
Available means active and eligible. Due and evidence counts cover active
members. Lists identify missing, hidden and unresolved members by row.

## Local planning

learning.plan requires now (UTC ms). Optional limit is 1–10000 (default
20). Exam, section and topic string filters (lowercase keys), study and
exclude (up to 1000 complete [exam,section,topic] paths) select eligible
active rows. Up to 500000 candidates. identity defaults to row, or use
delivered to suppress equivalent rows after ranking. Evidence remains
per row. The default daily policy selects due rows by due time then ID,
latest mistakes and unseen items, with no other backfill. dueBudget and
weakBudget apply to daily. maxNew limits unseen rows in all policies.
Each defaults to limit and accepts 0–10000. Rows already due cannot bypass
their budget in daily. Shortfall is unused total capacity.

Other policy values are incorrect (ever wrong), blank (ever blank),
unseen, ungraded, firstWrong, latestWrong, confidentWrong, due,
lowEvidence (path with fewer than minimum graded rows), balanced and
adaptive-v2. A completed blank or pending item counts as presented.
Rank by latest Certain mistake, latest mistake, due, unseen, descending
failure count, oldest last presentation, then ID. Interleave one row
per current path each round. For adaptive-v2, when total presentations
among candidates modulo three equals two, unseen takes precedence.
For exact order use exam.practice. Pass a nonempty plan to exam.startPlan
on the same handle. It checks token, ordered IDs and generation, then
revalidates eligibility and optional marking. Refresh after conflicts.

learning.recommend uses the same scope, now and limit with row identity.
Returns up to 1000 suggestions in path order plus total. Reasons are
explicit product rules. minimum defaults to 5 unique graded rows
(1–10000). Below that only insufficientEvidence and factual counts or
coverage flags apply. percent defaults to 70 (0–100), compared strictly
against first or latest correct over graded, and graded over available.
Repeated errors means at least two failures. Pass the suggested plan
to learning.plan. These operations make no writes or scientific claims.

## Results

exam.scoring takes session. Missing sessions return NOT_FOUND and open
sessions conflict. This read-only operation returns the original result.
It replays the stored snapshot, responses and marking and verifies every
aggregate field before providing single-item contributions. When replay
does not reconcile, basis is unavailable and items is null. Verified
replay identifies consistency with this scoring policy, without asserting
historical algorithm provenance. A partial rule deduction is the raw
extra-choice penalty before the zero floor. Percent divides stored points
by maximum, accuracy divides correct by correct plus wrong. Undefined
ratios are null. Older snapshots without sourceRevisions report
unknownRevision. New snapshots identify the exact question revision.
An explanation string is read from that version in the live row or archive.
A missing string is absent. Current edits never supply historical text.

## Deep health

workspace.health reads the open schema-4 workspace. Optional limit 1–1000
(default 100) bounds returned findings. Codes identify SQLite integrity,
references, identity, projection drift, revision chains, snapshot array and
response validation, review shape, profile JSON shape, set membership and
concept link order. Row is a local integer identifier (0 for file-level
findings, SQLite rowid for profiles and sets). Structural read failures
can still return STORAGE. Reprojection differences can reflect an older
parser. The check makes no repairs, does not replay every historical
marking rule, and cannot substitute for a verified backup or inspection
of an unopened file.

## Period comparison

learning.compare requires before and after, each with nonnegative UTC ms
from (inclusive) and until (exclusive), from less than until. Optional
study restricts both periods to the set's current membership. Windows
can overlap. First and latest use completion sequence, even under clock
regression. Change is after minus before. Coverage divides currently
active graded rows by active rows, repeatShare divides repeated grades by
all grades. Null denominators propagate to changes. Each period provides
explicit confidence counts for Guessing, Unsure and Certain. Missing
confidence contributes only to general evidence. No significance or
readiness estimate is inferred.

## Bounded blueprints

blueprint.bounded takes total (0–1000000) and up to 128 groups. Each
group reserves min (default 0), is capped by max (default total) and
has weight (0–10000, default 1). excluded true forces zero and forbids
a positive minimum. Distribute the residual by largest remainder with
input-order ties. Cap each share and redistribute overflow among groups
with room. Insufficient positive capacity is INVALID. Maximum operations
also accept settings mode bounded and per-group exam (in addition to
section and topic). Bounds allocate target counts before matching.
They do not let the matcher relax quotas after seeing the bank.
On exam.maximumPreview request guarded true for a handle generation
token, then pass token alongside unchanged settings to exam.maximum.
An intervening write conflicts. The token checks generation, not settings.

## Local lexical suggestions

question.similar requires an active row and optionally after (default 0),
limit (1–100, default 20) and percent (50–100, default 80). It scans
up to 4096 other active rows in ascending order per call and returns
next as the next after value, or null. Compare distinct, same-type prompt
strings by Jaccard overlap of case-sensitive whitespace-separated tokens.
Target prompt maximum is 16384 UTF-8 bytes. Longer candidates are skipped
and counted. Choices and raw resolved key differences are flags only.
Numbers and negation remain tokens. A high score can still indicate
opposite meanings. No suggestions enter grouping or grading.

## Update operations on ABI 1

Use a separate `:memory:` handle and pass an ordinary UTF-8 filesystem path.
No new C symbols or statuses are needed. Read the `compatibility` object from
`kernel.capabilities` and check individual `features` before calling.
Callers retain callback/context storage until synchronous return. Release
each returned response or error once with `hasu_free`. Never reenter from
a callback. All operations use separate SQLite connections to the path.

| Operation | Request fields | Successful result |
| --- | --- | --- |
| workspace.preflight | path, optional deep boolean, requiredFlags array, requiredBytes unsigned integer, previous object with minReadable and maxReadable | [Decision](COMPATIBILITY.md) including status, schema, targetSchema, canOpen, newWorkspace, requiresMigration, reversible and backup |
| workspace.migrate | path | [Committed migration report](MIGRATION.md) |
| workspace.backup | path, directory, optional diagnostics boolean | schema and requiresMigration as before |
| workspace.verifyBackup | path to published workspace.sqlite | schema, requiresMigration, verified, records and metadata |
| workspace.restore | same path and a new directory | same verification fields describing the backup, after destination verification and publication |

A successful preflight call delivers a **decision**, including negative
decisions. Only Compatible permits immediate normal open. A nonzero C
status never delivers a response. Existing codes are OK 0, INVALID 1,
STORAGE 2, CANCELLED 3, NOT_FOUND 4, INTERNAL 5, CONFLICT 6.
For migrate, verifyBackup, restore and backup with diagnostics enabled,
storage, cancellation and conflict errors carry JSON in the optional error
buffer. Read status, reason, recovery and optional primary sqliteCode.
Possible statuses include Cancelled, Conflict, VerificationFailed,
WorkspaceBusy, InsufficientStorage, ReadOnly, CorruptedWorkspace,
InvalidWorkspace and Unknown. Handle unavailable error buffers and
plain text for input, allocation or other boundary failures. Use the C
code first. Treat human-readable reason text as unstable.

Callbacks may report (0,0) during scans, including after page progress.
Only return from the call establishes completion. See [backup](BACKUP.md)
and the [executable examples](examples.jsonl).
