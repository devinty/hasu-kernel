# Development checkpoint

Base 174baefca2575b227e4f21eaeb7bbce4a3f4ce3f incorporates 9444102.
The complete production source was tested at f87092a497809ac6cff30583a81f962af287f4d4.
Later commits extend tests, measurements and documentation. ABI 1, schema
4, 0.1.0-alpha.1, MIT license and dependency pins are unchanged.

## Verified scope

- Discovery, projection-only summary pages with query-bound continuation
  and full authoring detail. Legacy browse tokens still bind only generation.
- Initial bounded raw inspection, including option ambiguity, marking,
  duplicate projections and warning truncation. No workspace writes.
- Explicit atomic patch/delete/restore and inverse edits. Tests cover
  1000 rows, stale apply/undo, final cancellation, process exit before
  commit and competing writers. No persisted batch identity.
- Greedy starvation reproduced and preserved for compatibility. Opt-in
  maximum matching passed 64 quota triples × 256 exhaustive assignments.
- Snapshot-path evidence separates repeated accuracy (10/11) from latest
  unique accuracy (1/2) and survives topic moves.
- Four clean Linux builds, installed C consumers, historical interop,
  separate sanitizer suites and 6000 bounded mutations passed. See
  VERIFICATION.md and BENCHMARKS.md for scope and reproduction.

## Next work

Run the Debug shared integrity target and extend diagnostics() in
tests/integrity.cpp with malformed inherited labels and mixed missing
prompts. Improve collection discovery in src/api.cpp and source checks
in src/import.cpp so recoverable records have precise paths and stable
error codes. Preserve atomic legacy import and safe syntax termination.
Measure peak allocations for adversarial documents and bound inspection
independently of input byte length. Add bulk no-op, classification alias,
cross-handle cursor and graph limit tests. Validate window edges, due,
blank and pending evidence and broader snapshot compatibility.

Still open are the advanced filtering and sorting policies, delivered
duplicate groups, recommendations, practice planning, review protection,
scoring explanations, deep health, wider process interruption/backup
tests, native platform runs and the separately gated schema designs.
No release or frontend adoption is implied.
Follow-up: ordinal diagnostic paths, mixed invalid records, context warnings, inspection guards, cursor/graph/bulk/window edge tests passed (tests/advanced.py).
Shared internal storage helpers extracted for upcoming query, practice and health modules. Debug shared suite 3/3 plus four ABI tests passed.
Exact source, delivered, ID and conflict groups plus retrospective duplicate-aware evidence passed six focused ABI tests. Next query and practice.
Advanced query passed all six orderings and compound predicates in tests/advanced.py. Next practice planning and guarded review.
Review read/rate and study.edit/summary passed nine ABI tests including stale cross-handle writes, cancellation, restart and hidden members.
Local recommendations and planning with guarded start passed ten advanced tests. Next scoring, snapshot provenance, health and analytics.
Verified scoring replay, partial penalties, blank denominators and revision-linked explanations passed eleven advanced ABI tests.
Health detected five seeded defects without writes. Debug CTest 3/3, 12 advanced tests and cross-binary process harness passed.
Window comparison and explicit confidence calibration passed timestamp ties, clock regression and unspecified confidence checks.
Bounded quota conservation and shortages passed 300 generated cases. Cross-exam constraints and guarded maximum preview tested.
Lexical comparison passed numeric and negation fixtures. Next process interruption and backup tests.
Recovery harness passed commit-hook termination in import, bulk, checkpoint, both completion protocols and real schema 1–3 upgrades. SQLite veto and page-limit failures, interrupted backup and retry checked.
Backup publication collision tests preserved symlinks and files and returned conflicts. Read-only destination parent produced STORAGE.
Eight process writer races and pinned WAL reader/backup against an unfinished import passed persisted checks.
Centralized contract discovery and write flags. All 75 advertised operations exercised by tests/examples.py against examples.jsonl.
External C-only consumer now exercises recommendations, scoring, backup, reopening and independent health, history, schedule, set and revision checks. Installed Debug shared passed.
Corrupt stored draft grades and invalid schedule state now return STORAGE instead of being submitted or overwritten. 17 advanced ABI cases and Debug shared CTest 3/3 passed.
Production source 8bc52c8 passed four clean builds and installed C, 75 examples and 17 advanced cases in each shared build. Additional exact allocation, matching, history and schedule oracles passed Release shared. Embedded static consumer passed.
ASan/UBSan/LSan/float-cast-overflow passed CTest plus optional 10000 requests and 1000 stored snapshot mutations. Library-only and six-symbol checks passed.
EVOLUTION.md describes owner-gated storage and interchange proposals. Pure decision and timing examples pass without any migration.

History scan milestone. Validated 3000 × 30 historical presentations and
19 advanced tests. The completion-order scan now uses the partial index
and checks processed count. Recheck all toolchains after parser changes.
