# Kernel architecture

The C boundary dispatches to native C++ algorithms and SQLite. The database is the authoritative store. Schema 4 uses application ID 1212240725 and rejects foreign and unknown schemas. Schema 1 workspaces upgrade transactionally and use session ID to break legacy completion-time ties. Original question payloads, inherited context and derived scoring projections commit together. Workspace row IDs identify records independently of source IDs.

Session snapshots hold the selected questions, settings and marking. Completion and response persistence commit atomically. The database also owns profiles, review schedules and concept links. A future complete migration must start with a user-authorized portable export, verify records and attempts and activate a new workspace only after commit.

Kernel owns question data, import/export, marking, classification, allocation, session state, history and learning evidence. Motion owns generic visual contracts. Desktop owns presentation and workspace lifecycle.

## Failure and resource boundaries

A workspace owns one SQLite connection. Each call parses input before opening
a transaction. Writers acquire the write lock with BEGIN IMMEDIATE before
reading state, including the completion check for a session. Statements and
transactions have scoped lifetimes. The kernel serializes and allocates the C
response before commit. Cancellation, validation failures and exceptions unwind
the transaction before control returns through the C boundary.

Opening a workspace resolves required columns inside the initialization
transaction. This checks schema shape without scanning all data. JSON reads
check byte lengths and reject missing, malformed or NUL-truncated values.
History, analytics and adaptive ordering share a chronological reader that
checks parallel array lengths before indexing. Analytics retains counters
per question and processes one attempt at a time.

Ordinary selection stops after enough eligible rows pass the filters.
Grouped and adaptive exams retain all matching candidates. Group allocation
is greedy in request order, so overlapping filters can exhaust a later group.
Listing, export and full history still construct entire responses in memory.
Question export omits profiles, sessions, reviews and concept links. Use a
consistent SQLite backup before upgrades and retain the original until validation.

Schema 4 retains the schema 3 development branch's revision archive and
indexed virtual columns. Its optional evidence and calibration caches are
unused and may be stale. Session snapshots remain authoritative. The active
bank excludes tombstones. Study sets hold bounded ordered row arrays and
retain references during reversible removal. Review due dates use an
expression index. Schema upgrades build indexes inside the opening transaction,
which may take time and additional disk space without progress callbacks.

## Refinement candidate

Normal opens use a writable SQLite connection. Inspection uses a separate
read-only connection and never invokes initialization. Backup pins a read
transaction, copies SQLite pages and checks the copy before
publishing a new file. Legacy migration validates foreign keys and JSON
syntax in the same transaction as DDL. Current-schema opens only resolve
columns. A preflight result is advisory and does not lock the source for
a later call.

Optional checkpoint state lives inside the open session snapshot. The
original items, row order and marking remain fixed. A checkpoint validates
the same response shapes used by scoring and increments a draft revision
under the write lock. Guarded completion uses the saved responses. The
canonical completed result and responses retain their existing columns.
There is no parallel results store. Evidence reads those columns, using
submission sequence for first/latest and timestamps for window membership.

Study and browse tokens combine a per-handle random identifier, SQLite
data_version for other writers and total_changes for local writes. A set
token also includes its ID. Tokens expire on reopening and can conflict
conservatively. Row revision checks remain persistent. No new schema,
trigger or synchronization service is required.

Import keeps the parsed request and an ordered list of references sharing
inherited context. Projection, validation and insertion run per record.
Export validates and serializes one row at a time into the ABI output
string. Bulk input parsing and final output copies are still unbounded in
file size. Seeded draws shuffle identifiers lazily and fetch projections by
primary key. Full Unicode case folding runs in a connection-local ICU
function registered for direct use only. SQLite progress polling makes
long filtered scans cancellable even when no rows match.
