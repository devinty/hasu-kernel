# Engine refinement contracts

These opt-in operations use the existing ABI 1 hasu_call convention. Desktop
can keep its d88ea14 pin until integration testing. Schema 4, the C header,
status values and buffer ownership stay unchanged. Older builds return
HASU_NOT_FOUND for unknown operations. Use the same serialized worker and
free output or error with hasu_free. Examples show JSON wire values. Unless
specified otherwise, invalid input returns HASU_INVALID, absent IDs return
HASU_NOT_FOUND and database failures return HASU_STORAGE. A nonzero callback
at any reported step returns HASU_CANCELLED. Import and preview can poll
during parsing. There is no callback during lock waits or the final ABI transfer.

## Protect a workspace before opening

1. Open a temporary `:memory:` handle. Call `workspace.inspect` with
   `{"path":"/data/study.sqlite"}` → `{"schema":2,"requiresMigration":true}`.
   This opens a separate read-only SQLite connection without creation or
   migration. It checks the application ID, version and required columns.
   It does no full content scan and has no progress callback. Unknown formats
   or versions conflict. Missing, inaccessible or malformed databases and
   missing columns return HASU_STORAGE. Never reinterpret failure as permission
   to create or replace a file. Use normal filesystem paths, no SQLite URIs.
2. Stop other writers before the final backup and upgrade. Use
   `workspace.backup` with
   `{"path":"/data/study.sqlite","directory":"/private/backup-1"}` →
   `{"schema":2,"requiresMigration":true}`. Use a trusted private parent
   directory and a new child name. Existing directories conflict. The Kernel
   pins a read transaction, copies via sqlite3_backup in 128-page steps,
   checks schema, integrity_check, foreign keys and stored JSON syntax, and
   publishes the closed copy without replacing workspace.sqlite. Initial progress is (0,0),
   then pages copied and total. Verification can poll with (0,0). Ignore incomplete
   files after failure or process termination. Only accept a successful call.
   Writes committed after the read snapshot are excluded. Source and copy
   retain the original version. The checks cannot detect all semantic corruption.
3. Confirm the reported schema and migration choice. Open the original only
   after backup succeeds. hasu_open upgrades 1–3 atomically, now also checking
   references and JSON syntax before migration. Schema 4 opens still check
   layout without a full scan. A read-only handle is unsuitable for normal
   open. hasu_open cannot be cancelled. Use workspace.migrate for cancellable upgrades.
4. On failure close all handles and inspect again. For rollback, keep the
   backup intact. Run workspace.restore with the verified backup's workspace.sqlite
   as source and a fresh restore directory. Inspect and select the new copy
   with a compatible binary. Never overwrite a live database, transplant WAL
   files or edit user_version. Opening a legacy copy with this build upgrades
   it. Use the earlier compatible binary for downgrade recovery. Question export
   cannot restore sessions, memberships, revisions or schedules.

## Examination continuity

- `exam.preview` accepts the same settings as exam.start, including a profile.
  `{"count":3}` → `{"available":false,"groups":[{"requested":3,"filled":2}]}`.
  One entry per allocation in request order, or one for the whole exam.
  Filled is capped at requested. The same greedy selection and adaptive
  ordering run with the same bank progress. No session or reservation is
  created. On a start conflict refresh the preview and highlight short groups.
- `exam.open` lists unfinished session IDs in ascending order.
  `{"limit":1,"after":0}` → `{"sessions":[7],"next":7}`. Follow next as
  exclusive after until null. Limit defaults to 100, range 1–1000.
- `exam.resume` takes `{"session":7}` →
  `{"session":7,"questions":[{"prompt":"Example","type":"fill","choices":[],"multiple":false,"exam":"","section":"","topic":"","scenario":""}],"revision":0,"draft":null}`.
  Uses the original learner view even after bank edits. Works for legacy
  open exams and practice. No solution or rubric is exposed by the projection.
- `exam.checkpoint` saves a complete draft in the session snapshot.
  `{"session":7,"revision":0,"position":0,"elapsedMs":1200,"responses":[{"skipped":true}]}`
  → `{"session":7,"revision":1}`. Resume now includes revision 1 and a draft
  with revision, position, elapsedMs and responses. Supply a zero-based
  position, nondecreasing client-measured elapsed milliseconds and one
  response per item. This records time without enforcing a deadline.
  Use {} for unanswered. Skipped true requires unchecked empty selection.
  Both score as blank and remain distinguishable in review.responses.
  The existing checked-empty rule still yields wrong. Grade is forbidden.
  Open listing, resume and checkpoint report per item and support cancellation.
- `exam.finish` takes `{"session":7,"revision":1}` and returns the standard
  exam.complete result, including e.g. `{"states":["blank"],"blank":1}`
  among its fields. It submits exactly the stored draft. No responses argument,
  scoring callback or separate grading step. Save the last changes first.
  A nonempty essay is pending. Missing draft, stale revision or closed exam
  conflicts. Reload on conflict. Completion is atomic and final.
  Existing exam.complete still accepts explicit responses and bypasses
  checkpoint protection. Use one submission protocol per exam. No schema
  change is needed. The snapshot retains its last draft after submission.

## Bank and study-set concurrency

Use one long-lived handle. Tokens are opaque strings scoped to that handle.
They combine a connection nonce, SQLite data_version and total_changes.
Any intervening workspace write can invalidate a token, including unrelated
writes or some rolled-back changes. Tokens are concurrency checks, never
authorization. On HASU_CONFLICT refresh, reconcile changes and explicitly
save again. Never retry stale input automatically. Reset filters by dropping
both after and token. A new handle always starts a new read.

- `question.browse` accepts question.page filters. Example
  `{"search":"straße","contains":true,"scope":"all","limit":25}` →
  `{"items":[],"next":null,"token":"T"}`. Items match question.page.
  Supply the returned token with every after cursor. Keep filters constant.
  Missing required token is invalid. The default scope is prompt. All adds
  individual projected choice texts and the original string explanation field.
  Prefix is default. ICU default full case folding handles Straße/STRASSE.
  No normalization, accent stripping, locale rules or wildcard expansion.
  This scans candidates. For indexed ASCII prefix matching keep question.page.
- `question.facets` uses the same filters and token protocol plus by equal
  to exam, section, topic or type. `{"by":"topic","section":"A","limit":1}`
  → `{"items":[{"label":"","count":2}],"next":"","token":"T"}`.
  Counts include all specified filters. Omit the selected dimension's filter
  to see alternatives. Labels sort by SQLite BINARY order. Pass next as
  exclusive string after, including empty string. Only null means done.
  Both operations use limits 1–1000, default 100. Progress includes (0,0)
  scan polls and emitted item counts with unknown total. Cancel either.
- `question.patch` with `{"row":7,"revision":2,"fields":{"prompt":"Edited"}}`
  → `{"row":7,"revision":3}`. Replace named top-level values in place.
  Omitted fields survive, including dictionary order and unknown metadata.
  Null is literal. Nested objects are replaced as units. Preserve source
  aliases. Same revision, id/uid protection, cancellation, undo and validation
  as question.revise. Deleted rows conflict. No partial bulk write protocol.
- `study.create` with `{"id":"Plan","rows":[]}` → `{"id":"Plan","count":0}`.
  Existing ID conflicts. `study.read` with `{"id":"Plan"}` →
  `{"id":"Plan","rows":[],"token":"S"}`. `study.replace` with
  `{"id":"Plan","rows":[3,1],"token":"S"}` → `{"id":"Plan","count":2}`.
  Read again for a fresh token. `study.remove` with `{"id":"Plan","token":"S2"}`
  → `{"id":"Plan"}`. Tokens also bind the set ID. Creation and replacement
  report and can cancel per member. Read and removal have no callbacks.
  Legacy study.save/delete remain unconditional. Use these guarded operations
  for all editors. A bookmark list is an ordinary set. Profile settings,
  ordered memberships, open snapshots and completed results remain separate.

## Import preview

Send the exact original UTF-8 bytes to `question.preview`, then to
question.import only after confirmation. For example
`[{"prompt":"Unkeyed"},{"prompt":"Explain","type":"essay"}]` →
`{"total":2,"eligible":1,"unresolved":1,"unresolvedIndices":[0]}`.
No writes, reservations or duplicate suppression. Eligibility means usable
for selection, including descriptive items. The array contains at most
the first 100 zero-based flattened source positions excluded from exams.
Invalid input fails the whole call, with the same validation and error text
as import. Progress polls with unknown total before and during parsing and
collection, then reports each record against the full count. Cancellation discards all work. Both
paths parse the full request, borrow records and project one item at a time.

Supported input is one JSON record, arrays, nested collections, JSON Lines
with one object per nonblank line or comma CSV with a header and equal-width
rows. UTF-8 BOM and surrounding Markdown fences are accepted. CSV supports
quoted commas, doubled quotes, CRLF, multiline values and empty cells. Blank
rows are ignored. Duplicate normalized headers, malformed quoting, invalid
UTF-8, duplicate JSON keys, invalid collection members, unsupported response
types and negative numeric tolerance fail. Duplicate records and IDs append.
CSV cells remain strings. JSON-encoded choice lists and dictionaries are
interpreted in source order. Preserve raw JSON key order across transfers.

Use questions arrays with exam, domain/section, module/topic and scenario
wrappers. Prompt aliases include question, questionText, questionBody, stem,
statement and text. Choices include options, alternatives, answers, responses,
answerChoices and answerOptions. Answer fields include correct, explicit
index aliases, answer, key and solution. The exact precedence is in
src/import.cpp. Missing or ambiguous keys may remain unresolved. Nonnumeric
optional marks may remain source-only. A nonblank nonnumeric tolerance
makes a newly projected numerical record unresolved. Review imported material
before use. A bank has no enforced envelope version. Unknown record metadata is kept, arbitrary wrapper metadata is
not part of portable export. Only fancy.ai-exam-profile schema 1 is supported
for portable profiles. Binary documents, spreadsheets, XML and arbitrary
legacy workspaces have no import contract.

## Evidence and workload

`learning.evidence` accepts `{}` or a UTC epoch millisecond range such as
`{"from":0,"until":86400000}` (inclusive start, exclusive end). Example

```json
{"sessions":3,"correct":3,"wrong":1,"blank":4,"pending":1,"graded":4,
 "uniqueGraded":2,"firstCorrect":1,"latestCorrect":2,"repeatGrades":2,
 "coverage":{"active":3,"presented":2,"graded":1}}
```

- Sessions counts completed submissions. Each presentation contributes one
  stored state. Graded = correct + wrong. Overall item accuracy is correct /
  graded. Repeated answers each count. Blank and pending are excluded.
  The score's gradable field uses different marking rules.
- FirstCorrect and latestCorrect each use uniqueGraded as denominator.
  Each distinct row contributes its first and last correct/wrong state in the
  window by completion sequence, even if timestamps tie or regress. Legacy
  schema 1 uses its reconstructed ordering. RepeatGrades = graded − uniqueGraded.
  History includes deleted rows. Revisions retain row identity.
- Coverage uses the current active bank, including unkeyed records. Presented
  and graded count distinct currently active rows with any presentation or
  any correct/wrong response in the window, respectively. Divide by active.
  Show no evidence for any zero denominator. Never infer mastery from repeats.
- Compare adjacent ranges and use learning.breakdown for snapshot labels.
  Show absolute sample sizes with accuracy. Let learners choose a topic and
  preview the current label filter before starting. learning.analytics confidence
  bins only include explicit confidence on correct/wrong responses. Use each
  bin's graded count as denominator. No thresholds, predictions or readiness
  claims are implicit. Evidence reports progress per historical session and
  polls per 1,024 active IDs in the second phase. Cancellation stops the read.

`review.workload` with `{"now":600000}` →
`{"scheduled":2,"due":1,"nextDue":86400000}`. Counts active rows with stored
schedules. Due includes equality. NextDue is the earliest strictly future
due time or null. Reports per schedule and supports cancellation. Use
review.due for the actual queue. Schedules may belong to questions that no
longer qualify for practice. Recheck selection after edits.

## Reproducible selection

`exam.drawPreview` and `exam.draw` take
`{"seed":42,"excludeSeen":true,"settings":{"count":3}}`. Settings are an
exam.start request, including profile lookup. Preview returns, for example,
`{"available":false,"groups":[{"requested":3,"filled":2}]}`. Draw returns
the standard start payload with session and ordered learner questions, or
HASU_CONFLICT on underfill. Seed is required, from 0 through INT64_MAX.
ExcludeSeen defaults to false. True removes any row presented in a completed
attempt, including blanks and pending items. Open sessions do not count.

For the same workspace rows, content, settings and relevant history, each
draw begins with ascending active IDs after exclusions. MT19937-64 draws
an unsigned value, rejecting values below 2^64 modulo remaining size.
Take the remainder as a zero-based index, replacing that slot with the
last remaining ID. Apply eligibility and filters in that order, then stable
adaptive ranking when enabled, then greedy group allocation. Choices stay
in source order. Use exam.practice for explicit row order. Preview does
not reserve rows. Cancellation checks occur while scanning exclusion history,
every 1,024 bank IDs and per candidate. Each phase can reset progress.
Retry with the same seed only if workspace data remains unchanged.

## Eligibility filter

On this hardening candidate, question.browse and question.facets accept
an optional boolean eligible. For example, `{"eligible":false,"limit":25}`
returns the usual items, next and token fields for unresolved active rows.
`{"by":"topic","eligible":true}` counts gradeable or manually assessable
items by topic. The filter uses the saved projection and the examination
predicate before pagination or grouping. Re-previewing a source record
instead could give different results after importer changes. With deleted
true the predicate tests content only. Restore before practice. Omission
keeps prior behavior. A non-boolean is HASU_INVALID. Scan cancellation,
threading, buffer ownership and tokens are unchanged. No schema change or
eligibility cache. This filter parses candidate projections and may scan
many rows. Older builds ignore the unknown field. Gate use on a verified
commit. Legacy question.page has no eligibility filter.

## Optional schema 4 workflow

1. Inspect the workspace and make a snapshot backup in a trusted private
   directory before testing. Keep the original closed when restoring.
   Existing schema 4 needs no migration. Follow the earlier migration
   procedure for schemas 1–3. Check kernel.capabilities with {} after
   opening a handle. On NOT_FOUND retain the legacy integration.
2. Use question.inspectImport on raw source. Surface errors before import.
   After import, request question.summaries and fetch question.detail
   on demand. Use existing question.facets for counts. Keep cursors on
   the same handle and discard them on mutation. Prepare bulk edits from
   explicit row revisions and preserve the returned undo object locally.
3. Keep study.create/read/replace for ordered memberships. Use
   exam.maximumPreview and exam.maximum with the same settings for
   overlapping quotas. Preview never reserves rows. Refresh on CONFLICT.
4. Resume and checkpoint by draft revision, then finish the saved draft.
   Keep authoring detail and inspection separate from learner views.
   Review via exam.review. No new historical explanations are inferred.
5. Use learning.hierarchy for first and latest unique accuracy alongside
   response accuracy. Continue review.workload, review.due and explicit
   review.record. The latter is still unguarded. Test two windows editing
   one bank, a stale draft, a cancelled bulk edit and a restored copy
   before adopting a new pin. No Desktop pin change is included.
Backup publication uses Linux no-replace rename when available and exclusive hard-link creation elsewhere. The fallback requires a filesystem supporting hard links. The parent and newly created directory must remain private and trusted throughout the operation.

## Consumer adoption

Start with an in-memory handle or the intended open workspace. Call
`kernel.capabilities` with `{}` and check the desired name in features
for contract version 1. Keep the legacy path on HASU_NOT_FOUND. See
[all request and response pairs](examples.jsonl) and [limits](API.md).

- **Authoring** — Inspect before atomic import. Use question.query for
  combined filters and ordering. Restart pagination after a filter or
  generation change. Facets use their own supported filter set. Confirm
  bulkPreview conflicts before bulkApply. Keep the exact undo descriptor.
  Review duplicate, conflicting and lexical candidates manually.
- **Setup** — Validate saved members with study.summary and apply tokened
  study.edit. Choose blueprint.bounded for caps. Existing greedy allocation
  can underfill overlapping quotas. Use maximumPreview and maximum where
  exact feasibility matters. Seeded draws remain a distinct policy.
- **Active session** — Keep responses and positions in snapshot order.
  Serialize checkpoint and finish using the returned revision. After a
  conflict resume and reconcile explicitly. Legacy exam.complete bypasses
  draft protection. Use one protocol per session. Elapsed time is supplied
  by the client. Persist elapsed progress before pausing. Reconcile time
  locally after restart, including offline and accommodated periods. Never
  infer automatic submission from a clock adjustment or an expired timer.
- **Review** — Read exam.scoring only after submission. Handle unavailable
  replay, pending items, unknown revisions and missing explanations.
  Retry mistakes or blanks through explicit practice. Never substitute a
  current answer or explanation for unavailable historical content.
- **Learning** — Show sample counts and null denominators. Present repeated,
  first and latest accuracy independently. Label current retrospective
  equivalence separately from historical paths. Use learning.compare
  for UTC windows and learning.recommend for inspectable reasons.
- **Queue** — Preview learning.plan, show shortages and refresh on a stale
  exam.startPlan. Use review.read then review.rate for an explicit rating.
  Refresh on conflict. Existing review.record remains unguarded.
- **Storage** — Inspect unopened files before migration. Take a verified
  backup in a trusted directory, open a separate copy, check workspace.health
  and verify expected counts, history and resumable sessions. Preserve
  originals through recovery. Join workers before closing a handle.
