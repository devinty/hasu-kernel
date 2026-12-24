# Kernel architecture

The C boundary dispatches to native C++ algorithms and SQLite. The database is the authoritative store. Schema 4 uses application ID 1212240725 and rejects foreign and unknown schemas. Schema 1 workspaces upgrade transactionally and use session ID to break legacy completion-time ties. Original question payloads, inherited context and derived scoring projections commit together. Workspace row IDs identify records independently of source IDs.

Session snapshots hold the selected questions, settings and marking. Completion and response persistence commit atomically. The database also owns profiles, review schedules and concept links. Update migrations require a complete snapshot and verified transaction. The consumer selects the active path.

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
Ordinary and seeded grouped selection assign each candidate to the first
matching group with remaining capacity. This preserves greedy request order.
Flattening groups in request order preserves item order within each group.
Overlapping filters can still exhaust a later group. Preview stores counts.
Adaptive selection retains candidates to apply its stable ranking first.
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
structure with the normal stored-record parser in the same transaction as DDL. Current-schema opens only resolve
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
Export validates and serializes one row at a time into a growing malloc-owned
buffer. The same buffer transfers to the caller after commit. Bulk input parsing and final output copies are still unbounded in
file size. Seeded draws shuffle identifiers lazily and fetch projections by
primary key. Full Unicode case folding runs in a connection-local ICU
function registered for direct use only. SQLite progress polling makes
long filtered scans cancellable even when no rows match.


## Implementation boundaries and concurrency

| Responsibility | Owner |
| --- | --- |
| ABI, workspace lifetime, queries and operation dispatch | src/api.cpp |
| Connection setup, layout, preflight, migration, backup and restore | src/workspace.cpp |
| Shared SQLite transaction and statement guards | src/storage.hpp |
| Document parsing, source aliases, inherited context and scoring projection | src/import.cpp |
| Eligibility, response validation, scoring, quotas and scheduling | src/engine.cpp |
| Internal JSON, failure, callback and integer helpers | src/engine.hpp |
| Independent workflow scheduling and shutdown | Consumer |

Each connection enables and checks foreign keys and uses a five-second
busy timeout except for nonwaiting preflight probes. Kernel retains SQLite journaling and synchronization defaults.
The library assumes a thread-capable SQLite build. Separate handles may
run concurrently. Writers acquire BEGIN IMMEDIATE. No callback may re-enter
Kernel. Parsing polls take place before the transaction. A callback during a
write holds the transaction open. The busy timeout is not a shutdown timer.

Question projections are derived separately from preserved records. The
stored eligibility SQL predicate delegates to the examination predicate,
avoiding duplicated policy or a cache. Selection uses row order, explicit
practice order or per-call seeded draws. System time stamps completion.
The unique sequence breaks ties. No global random sequence controls draws.
Only the connection nonce uses SQLite randomness. API dispatch still owns
the transaction boundary for all operations. No additional repository or
service layer participates in persistence.

### Schema 4 extensions

Compact reads share browse SQL, filtering and cancellation. Summary
serialization uses one scoring projection at a time. Searching explanation
text still reads the source through SQLite. No persisted search index or
evidence cache is added. Bulk writes reuse the ordinary archive and
revision transaction. A descriptor identifies an expected post-edit row
version. Schema 4 stores neither batch identity nor visibility in the
archive, so visibility reversal uses the explicit inverse action.

Maximum allocation keeps SQL and snapshot construction in api.cpp and
isolates residual graph logic in matching.cpp. The network has one
source edge per group, one unit edge per match and a unit sink edge per
row. Integral flow conserves quotas and row uniqueness. When the sink
is unreachable the residual cut certifies maximum fill. Group scanning
takes O(bank rows × groups) filter comparisons plus projection costs.
For V vertices and E edges, graph storage is O(V+E) and Dinic's general
time bound is O(V²E). Ordered node lookup adds O(E log V). Seeded draws
also retain the legacy active ID permutation and optional seen set.
The matching limits do not bound those earlier scans.

Hierarchy aggregation reads validated snapshots in completion order.
Classification paths are arrays, avoiding ambiguous concatenated labels.
The active-row pass intersects present membership with historical grade
identities. No history is rewritten, even when a source record moves.

## Schema 4 module boundaries

The C entry points and transaction dispatch remain in src/api.cpp.
src/contracts.cpp lists public operations and their write flags.
src/storage.hpp shares statement ownership and validated iteration across
query, evidence, duplicates, planning, organization, results and health.
Algorithms with independent tests such as matching remain separate from
storage. No module creates a worker or an authoritative auxiliary cache.

Completion-order scans specify the partial index predicate and check
the visited count against all submitted sessions. A missing or invalid
order fails the read. A single validated snapshot is passed to the visitor
with moved response and result arrays. Aggregators may retain per-row
state. Small JSON objects check the first sixteen names linearly and
larger objects keep remaining names in an ordered set. Both collections
are checked for later duplicates. The parser still materializes its input.

Snapshot revision references use the existing row archive. Explicit
question edits preserve row identity and advance revisions even on undo.
Study membership and concept edges use local IDs across visibility changes.
Read guards bind to a workspace handle and generation where specified.
Question and draft revisions survive reopen. A new handle must refresh
transient guards. See [contracts](API.md) for operation-specific rules.

## Update boundary

Maintenance uses isolated connections. The operation registry marks writes
to the supplied handle. A path operation may write a separate file even
when its registry entry is read-only for the calling handle. Preflight
uses SQLite VFS reserved-lock checks and a transient shared probe of WAL
writer slot zero on pinned SQLite 3.46.1. Revalidate that convention on
SQLite or VFS changes. No immutable URI shortcut bypasses live WAL data.
The host coordinates writer shutdown, retention, compatibility of older
binaries and selection of the recovered path. No updater tables exist.
