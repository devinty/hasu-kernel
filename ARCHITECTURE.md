# Kernel architecture

The C boundary dispatches to native C++ algorithms and SQLite. The database is the authoritative store. Schema 2 uses application ID 1212240725 and rejects foreign and unknown schemas. Schema 1 workspaces upgrade transactionally and use session ID to break legacy completion-time ties. Original question payloads, inherited context and derived scoring projections commit together. Workspace row IDs identify records independently of source IDs.

Session snapshots hold the selected questions, settings and marking. Completion and response persistence commit atomically. The database also owns profiles, review schedules and concept links. A future complete migration must start with a user-authorized portable export, verify records and attempts and activate a new workspace only after commit.

Kernel owns question data, import/export, marking, classification, allocation, session state, history and learning evidence. Motion owns generic visual contracts. Desktop owns presentation and workspace lifecycle.
