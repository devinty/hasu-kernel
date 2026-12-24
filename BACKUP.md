# Complete workspace backup and recovery

A question export carries portable bank data. A SQLite snapshot also
preserves deleted records, revisions, sets, profiles, attempts, responses,
review state, links, drafts and otherwise unknown database contents.
Treat both database and manifest as private data. Use trusted, private
directories with distinct, unused child names and no concurrent changes
to the destination. Keep the original backup immutable.

On a memory handle call these operations in order.

1. `workspace.backup` with
   `{"path":"study.sqlite","directory":"before","diagnostics":true}`
   returns e.g. `{"schema":3,"requiresMigration":true}`.
2. `workspace.verifyBackup` with `{"path":"before/workspace.sqlite"}`
   returns verified true, schema, requiresMigration, records and metadata.
   The same metadata is stored in before/manifest.json with format
   hasu.workspace.v1, creation time createdMs (UTC Unix milliseconds),
   kernel release, schema, bytes and table counts. See the complete
   [wire examples](examples.jsonl).
3. For recovery call `workspace.restore` with
   `{"path":"before/workspace.sqlite","directory":"recovered"}`.
   Kernel checks the source inside a pinned read transaction, copies
   and verifies the destination, then publishes recovered/workspace.sqlite.
   The response describes the input snapshot. Restore leaves its schema
   unchanged. The output is a working database. Preflight it with the
   intended reader before selecting that path. Retain both the backup
   and the displaced workspace until recovery has been confirmed.

SQLite online backup copies 128 pages per step from a consistent snapshot,
including committed WAL changes. Later writes can be absent, so stop writers
before a final upgrade snapshot. SQLite integrity_check, foreign_key_check,
layout and stored data checks run before publication. The manifest is
written before the database appears under its final name. Publication uses
no-replace rename on Linux where available or a hard link on supporting
filesystems. A partial directory, incomplete.sqlite or manifest alone is
never a completed backup. A crash may leave temporary files. Retry with a
fresh destination. A missing or inconsistent manifest blocks restore.
For a legacy manifestless file, preserve it and use workspace.backup to
create a new verified snapshot from that file.

Return nonzero from a callback to cancel. Page progress can reach total
before validation finishes. Failures leave existing destinations alone.
Use diagnostics for structured backup errors. Verification catches storage
and structural damage. It provides no proof of authenticity or protection
against valid-looking edits or substitution. Atomic publication does not
guarantee directory durability after power loss. Keep independent copies.
Kernel never switches paths, prunes backups or replaces live files.
