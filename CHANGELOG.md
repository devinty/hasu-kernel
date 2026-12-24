# Changelog

## Unreleased · ABI 1 · schema 4

### Workspace updates

- Extend capability discovery with schema ranges, paths and recovery features.
- Add workspace.preflight, workspace.migrate, workspace.verifyBackup and workspace.restore.
- Verify legacy migrations transactionally and publish backup metadata.
  Preserve the existing C header, status numbers and schema 4.

### Next-generation development branch

- Compose bank filters and search scopes, compare exact keys and suggest lexical matches.
- Edit ordered sets, guard review ratings and validate advisory plans at start.
- Bound weighted quotas, compare periods, group evidence and explain recommendations.
- Verify stored scores against snapshot replay and look up captured explanations.
- Inspect health, reject invalid drafts and schedules, and publish backups without replacement.
- Use indexed completion order for evidence and reduce transient JSON allocations.
- Exercise all 75 wire contracts and expand process recovery, mutation and C consumer checks.
- Discover contracts and inspect raw imports without writes.
- Page compact summaries, fetch exact rows and reverse guarded bulk edits.
- Opt into maximum feasible quota assignment and historical path evidence.
- Preserve ABI, existing greedy selection, release identifier and schema.

### Integrity hardening after f7ad111

- Reject oversized JSON integer tokens before they can round source IDs.
  Preserve unresolved explicit keys without guessing a replacement. See
  [compatibility details](API.md#source-and-assessment-integrity) before import.
- Poll during import parsing and redact JSON parser diagnostics. Callers
  continue to own callback context until the synchronous call returns.
- Verify foreign-key enforcement, core identity constraints, completion
  sequence uniqueness and stored data before legacy migration. Incomplete
  or corrupt workspaces may fail earlier. No migration of existing schema 4.
- Add optional eligible to guarded browsing and facets. Stream nonadaptive
  grouped selection and transfer a single export buffer to the caller.
- Extend external consumer, migration, allocation, grading, lifecycle and
  bounded mutation tests. No new symbols, runtime dependencies or schema.

### Refinement candidate after d88ea14

- Add read-only inspection, verified SQLite snapshot backup and validation
  of legacy JSON syntax and foreign keys before committing upgrades.
  Normal opens now reject read-only connections explicitly.
- Add opt-in guarded cursors and set edits, Unicode search, facet counts,
  field patches, import preview and lower-memory import and export.
- Add preview, checkpoint, resume, guarded submission, reproducible draws,
  first/latest evidence and due workload. Keep the existing selection,
  grading and scheduling rules. No new C symbols or schema version.
- See [contracts and recovery](REFINEMENT.md), [integration gates](ROADMAP.md)
  and [Linux measurements](BENCHMARKS.md).

### Desktop workflows

- Add indexed question pages, revisions, reversible deletion, ordered sets,
  exact-row practice, snapshot review, recent results, historical breakdowns
  and due retrieval. See [Desktop integration](API.md#desktop-workflow-candidate).

### Import compatibility

- A nested bank with a generic `text` heading and `questions` now imports
  its children when no specific prompt field is populated. An option list
  on a promptless record can no longer create questions from option text.
- Null and blank alias fields give way to populated alternatives. For
  example, an empty CSV `Correct` cell no longer masks a typed `Answer`.
  Source records keep their original fields and cell values.
- These corrections apply on import. Existing scoring projections, snapshots
  and results are unchanged. Reimporting an affected source can therefore
  yield different eligibility or grading. Import appends records, including
  duplicates. Do not automatically reimport into an existing workspace.
- No Desktop API or schema changes are required. Preserve JSON object
  order when transferring dictionary choices because choice indices depend
  on it. Question export carries original records and inherited context.
  Use a workspace backup to preserve history and results.

### Release audit

- **High** — Unchecked conversions could select a different session or
  overflow on malformed input. Identifiers and scheduling counters now
  require integer values in range. Blank numerical answers no longer earn
  credit for zero. Nonfinite totals cannot be persisted as JSON null.
- **High** — Missing or malformed stored JSON and mismatched session arrays
  could lead to invalid reads. The kernel checks lengths before use and
  verifies required columns before committing an upgrade. Tests cover
  rollback, retry and simultaneous submissions through independent handles.
- **Medium** — Duplicate JSON keys, excessive nesting and unsatisfiable
  all-zero weighted allocations now fail explicitly. CSV import preserves
  trailing spaces in the last cell. Review state stays within reusable bounds.
- **Medium** — Analytics streams attempts. Ordinary selection stops when
  filled, and grouped selection tracks consumed IDs in a set. Collection
  context extraction avoids copying the entire bank.
- **Build** — CI covers static and shared Debug and Release builds, installed
  C consumers, and a separate sanitizer build with float conversion checks.

### Compatibility and release gates

No new C symbols or dependencies. Schemas 1 through 3 upgrade atomically
to schema 4. Back up before opening. Older binaries reject schema 4.
Never manually lower the version.

Review [API changes](API.md#integration-candidate-clarifications) with
Desktop before merging. Test existing workspaces, cancellation, whitespace
answers and stricter validation against the pinned commit. Existing clients
using valid requests need no source changes. Keep the stable tag pending
cross-repository validation and release version selection.

Full-bank JSON responses and adaptive selection can still consume substantial
memory. Schema checks do not establish the semantic validity of every
stored record. The kernel does not repair corrupt files or provide a full
workspace interchange format. Dependency versions are exact, while the
CI base image and compiler packages can change over time.
