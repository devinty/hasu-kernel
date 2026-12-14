# Kernel architecture

The C boundary dispatches to native C++ algorithms and SQLite. The database is the authoritative store. Schema 3 uses application ID 1212240725 and rejects foreign and unknown schemas. Schema 1 workspaces upgrade transactionally and use session ID to break legacy completion-time ties. Original question payloads, inherited context and derived scoring projections commit together. Workspace row IDs identify records independently of source IDs.

Session snapshots hold the selected questions, settings and marking. Completion and response persistence commit atomically. The database also owns profiles, review schedules and concept links. A future complete migration must start with a user-authorized portable export, verify records and attempts and activate a new workspace only after commit.

Kernel owns question data, import/export, marking, classification, allocation, session state, history and learning evidence. Motion owns generic visual contracts. Desktop owns presentation and workspace lifecycle.

Schema 3 indexes virtual columns derived from the canonical projection for exam, section, topic, type and prompt. The current payload stays on the question row. Earlier payloads use the composite question and revision key in archive. Session snapshots remain immutable. Migration creates indexes and replays completed sessions once in chronology order, including the schema 1 tie rule. Any failure rolls back the entire upgrade.

Completion updates one evidence row per graded question and one calibration row per reported confidence in the session transaction. Analytics sums across attempted rows. Adaptive selection uses the latest graded outcome. A clock regression triggers chronological replay to preserve streak and spacing semantics. All writes must go through Kernel because direct changes to stored sessions bypass these updates.

Import processes top-level arrays, compact exported collections, JSON Lines and CSV record by record. Other nested wrappers use a parsed document. Listing and export serialize rows into a single response without building a bank-sized JSON tree. ABI 1 still requires the caller's complete request and a contiguous response. Use question.page for bounded reads.
