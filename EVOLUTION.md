# Proposed storage evolution and interchange

**Design only.** No operation or migration in this document is registered.
The development library reads and writes schema 4. Existing backup uses
SQLite's online backup API and remains the supported way to copy a workspace.
No current frontend needs to change its pin for these designs.

## Owner gate

Each persisted feature requires an isolated candidate, a reviewed schema
number and a verified restore drill. Schema 4 writers would ignore new
relationships. Do not store them in unused tables, profile settings or
question metadata. In particular, a grade correction cannot be represented
by overwriting a completed session without destroying the submitted result.

1. Stop writers, inspect, create a fresh private snapshot and verify the
   copy using the originating binary. Record the application ID and schema.
2. Work on a separate copy. Acquire BEGIN IMMEDIATE, recheck version,
   validate JSON, chronological references, revisions and foreign keys.
   Create the approved tables and unique indexes. Existing entries start
   with no decisions, dynamic definitions or enforced deadlines.
3. Validate counts and constraints and set user_version last in the same
   transaction. Failure or cancellation rolls back. A newer application
   version must reject a newer unsupported schema. Current schema 4
   binaries reject an unknown version at open with CONFLICT.
4. Reopen in the candidate. Compare source exports, hidden rows, archive
   chains, sets, snapshots, draft state, scores, reviews and links. Exercise
   the historical binaries against the new copy and assert rejection
   without writes. Interrupt each migration phase in child processes.
5. Activate only with the owner's approval and all handles closed. Preserve
   the original and backup. Restore by making another verified copy. Never
   lower user_version. Changes since migration require a reviewed reverse
   transfer before rollback if they must be retained.

## Append-only manual grading

Proposed decision columns are session ID (foreign key), zero-based item
position, positive revision, prior decision, decision, UTF-8 feedback and
recorded UTC milliseconds. Primary key is (session, position, revision).
Enforce append-only writes, including protection against UPDATE, DELETE
and replacement. Inside one immediate transaction validate the original
immutable position is a submitted pending descriptive response. Require
the exact expected previous revision (initially 0). Verify the previous
decision, reject overflow, and append revision plus one. A stale correction
conflicts and never retries. Values are correct, wrong and pending
(withdrawal). Feedback is at most 4096 encoded bytes. Time is 0 through
253402300799999. The revision orders decisions even when clocks regress.

Keep the submitted result and raw responses intact. Apply latest decisions
on a private copy, then score with the frozen original policy. This needs
a stored policy identifier for new submissions. Reject unsupported legacy
policies until replay compatibility has been established. A revised summary
includes each applied revision. Withdrawing a decision restores pending
and removes its contribution. Never count successive decisions as additional
presentations. Submitted evidence remains the default. An explicit revised
view counts at most one effective grade per session position, retaining
the original completion order and labelling retrospective changes.
Tests in tests/evolution_model.py check version conflicts, per-position
identity, withdrawals, immutable original results and negative contributions
under a small frozen example. They do not test SQL migration or concurrency.

## Organization, timing and review

A dynamic set needs its own identifier, positive definition revision,
filter-contract version, validated filter document and sort identifier.
Persist neither cursor nor resolved membership. Reject references to
dynamic sets in v1. Fixed-set references must use a persistent identity
with deletion detection. Evaluate against one read generation, supply now
explicitly for due filters and freeze selected IDs only on request into a
new ordinary set. Edits require the last definition revision. Unknown
filter versions fail closed.

Current elapsedMs is client-recorded active time, preserved at checkpoints
and nondecreasing. For an advisory timer use a client monotonic clock while
active, pause accumulation while paused and resume from saved elapsed time
offline. An accommodation adds nonnegative milliseconds to the configured
duration with checked arithmetic. Remaining time clamps at zero. Expiration
does not submit, delete or lock a draft. The example model tests the exact
boundary. Wall-clock changes have no automatic effect. An enforced policy
would require separate persisted deadlines, pause events, clock provenance
and rules for unavailable or regressing time. No tamper resistance is claimed.

Handle-scoped review guards expire on reopen. A durable audit would use
(question ID, revision) as the primary key with the previous schedule,
rating, calculated schedule, time and scheduler version, appended in the
same transaction as the current schedule. Backfill current state as an
explicit baseline with unknown prior ratings. Never infer a rating from
exam completion.

## Complete interchange proposal v1

A portable interchange is a sequence of UTF-8 JSON lines, uncompressed,
with no member paths, file references, URIs or executable content.

- Header declares format hasu-workspace, version 1, source schema 4,
  application ID 1212240725, millisecond units and required feature IDs.
  Reject unknown required features and versions before creating a target.
- Each following entity line contains an entity type and fields in fixed
  order. Preserve exact integral IDs as signed decimal strings, nested JSON
  columns as escaped original JSON text, nullable columns as JSON null,
  and array order unchanged. Reject duplicate keys, invalid UTF-8, nonfinite
  numbers, invalid references and duplicate identities.
- Order entities by the following list, then by primary key in ascending
  order (UTF-8 bytes for string IDs). Questions carry id, payload, context,
  projection, revision and deleted. Archive entries carry question ID,
  revision and payload. Profiles carry id and payload. Sets carry id and
  ordered rows. Sessions carry id, complete snapshot including settings,
  draft and source revisions, result, responses and completion order.
  Reviews carry question ID and schedule payload. Concept links carry
  their two ordered row IDs. No remapping, merging or recomputation of
  historical grades is permitted. Validate supplied projections against
  the recorded projection contract before accepting them.
- The final manifest contains entity counts, total preceding byte count
  and SHA-256 of every preceding byte including LF delimiters. Reject
  missing or trailing data. A digest detects accidental damage. It provides
  no sender authentication. Proposed ceilings are 64 MiB per line, 8 GiB
  total, ten million entities and JSON depth 272. Reject over-limit input
  explicitly without truncation. Test limit boundaries and round trips
  before accepting these limits as a supported contract.
- Import into a new private staging directory owned by the importer. Parse
  incrementally and insert in one transaction with foreign keys enabled.
  Poll cancellation between chunks, entities, validation steps and before
  commit. Verify manifest, schema, JSON, drafts, references, chronology,
  archive continuity and database integrity. Commit, close, reopen and
  verify counts, IDs, result equality and health before publication to a
  fresh name. Never replace an existing or open workspace. On failure close
  handles, roll back and remove only importer-owned temporary data. After
  interruption require a clean restart. No partial visibility or resume.

## Scaling gates

A future bounded streaming input contract would require an opaque,
handle-owned staging ID, monotonically numbered chunks, explicit end,
byte and record limits, cancellation and abort. Stage privately outside
the live database, validate through the normal parser, then activate under
one checked transaction. Disconnect or restart invalidates the staging ID.
ABI 1 still receives a complete NUL-terminated request.

No materialized evidence cache or approximate search index is introduced.
Any future persistent cache must record its algorithm and input generation
and rebuild from immutable attempts and active bank state. If an older
writer cannot invalidate it reliably, keep it out of schema 4.
