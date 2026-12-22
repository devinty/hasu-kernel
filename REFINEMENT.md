# Engine refinement contracts

These opt-in operations use the existing ABI 1 hasu_call convention. Desktop
can keep its d88ea14 pin until integration testing. Schema 4, the C header,
status values and buffer ownership stay unchanged. Older builds return
HASU_NOT_FOUND for unknown operations. Use the same serialized worker and
free output or error with hasu_free. Examples show JSON wire values. Unless
specified otherwise, invalid input returns HASU_INVALID, absent IDs return
HASU_NOT_FOUND and database failures return HASU_STORAGE. A nonzero callback
at any reported step returns HASU_CANCELLED. There is no callback during
JSON parsing, lock waits or final serialization.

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
   checks schema, quick_check, foreign keys and stored JSON syntax, and
   renames the closed copy to workspace.sqlite. Initial progress is (0,0),
   then pages copied and total. Verification has no callback. Ignore incomplete
   files after failure or process termination. Only accept a successful call.
   Writes committed after the read snapshot are excluded. Source and copy
   retain the original version. The checks cannot detect all semantic corruption.
3. Confirm the reported schema and migration choice. Open the original only
   after backup succeeds. hasu_open upgrades 1–3 atomically, now also checking
   references and JSON syntax before migration. Schema 4 opens still check
   layout without a full scan. A read-only handle is unsuitable for normal
   open. Opening and migration cannot be cancelled through the ABI.
4. On failure close all handles and inspect again. For rollback, keep the
   backup intact. Run workspace.backup with the backup's workspace.sqlite
   as source and a fresh restore directory. Inspect and select the new copy
   with a compatible binary. Never overwrite a live database, transplant WAL
   files or edit user_version. Opening a legacy copy with this build upgrades
   it. Use the earlier compatible binary for downgrade recovery. Question export
   cannot restore sessions, memberships, revisions or schedules.
