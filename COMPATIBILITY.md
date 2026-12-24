# Desktop handoff for automatic updates

Pin the reviewed feature commit by SHA. The handoff accompanying this branch
identifies the candidate. Kernel 0.1.0-alpha.1, ABI 1, application ID
1212240725 and SQLite schema 4 are independent identifiers. Use
`hasu_abi_version()`, then open `:memory:` and call `kernel.capabilities`
with `{}`. Feature values are operation contract versions. Older kernels
can lack the new keys even when their release strings match. Keep the old
binary's capabilities or an audited range for that exact build.

Schema 1–4 is readable for inspection and snapshots. Normal writable open
requires schema 4 and automatically upgrades 1–3. No read-only application
handle or downgrade migration is available. No compatibility flags are
required by these schemas. Unknown requested flags block the update.
Application package management and selection of the active workspace
path belong to the host.

## Decision before opening a path

Call `workspace.preflight` through `hasu_call`. Example input and result

```json
{"path":"study.sqlite","previous":{"minReadable":1,"maxReadable":3}}
```

```json
{"schema":3,"targetSchema":4,"canOpen":false,"requiresMigration":true,"backup":"mandatory","reversible":false,"newWorkspace":false,"previousCanRead":true,"rollbackRequiresRestore":true,"status":"MigrationRequired"}
```

The optional previous range must be contiguous. previousCanRead concerns
the observed schema. rollbackRequiresRestore compares the target schema
with that range. For normal application use also check the previous
writer range and feature set. Absent evidence means unknown. Never infer
support from the release number. Only use these hints after a positive
layout decision.

| Status | Desktop action |
| --- | --- |
| Compatible | Recommended snapshot, then open normally |
| NewWorkspace | Create only on intentional first use. Investigate a missing expected file |
| MigrationRequired | Stop writers, require verified pre-upgrade backup, then migrate |
| NewerSchemaUnsupported / OlderSchemaUnsupported | Keep file untouched and use a supporting Kernel |
| WorkspaceBusy | Close writers or wait, then repeat |
| ReadOnly | Fix access or work on a separately restored copy |
| InsufficientStorage | Free space and retry validation |
| UnsupportedFeature | Resolve required flags or unsupported legacy triggers |
| InvalidWorkspace / CorruptedWorkspace | Preserve original and sidecars, investigate or restore separately |
| Unknown or any unrecognized result | Stop and retain diagnostic information |

Preflight opens an existing database read-only, without creating a main
file, initializing, seeding or migrating. It checks the header identity,
essential layout and writer locks. A missing path with leftover journal
or WAL files is unsafe. Empty and truncated headers count as damage.
SQLite may create or maintain WAL and shared-memory sidecars. Keep those
with the workspace. Default checks avoid a bank scan. Request `deep:true`
for integrity, references, stored JSON and attempt structure checks.
This still cannot establish the correctness of every historical mark.
`requiredBytes` compares a caller's storage budget with available space
on the workspace filesystem. Check a separate backup volume independently.
File access and locks are point-in-time hints. Readers can delay commit,
directory permissions can block journals, and capacity can change.

## Integration sequences

A. **Compatible update.** Quiesce writers, discover capabilities, preflight,
take a recommended snapshot, open and check workspace.health.

B. **Migration.** Preflight before any file-backed open. Follow
[backup and verification](BACKUP.md), retain the snapshot, call
[workspace.migrate](MIGRATION.md), check the report and repeat deep
preflight. Open only after Compatible.

C. **Interruption.** Retain the whole source directory and verified backup.
Repeat preflight. If SQLite needs writable recovery of a hot journal,
preserve the original and use controlled writable recovery on an isolated
copy or restore the verified snapshot. Retry a remaining migration only
after confirming the original schema. If already upgraded, verify and open.

D. **Compatible rollback.** Close the newer application. Confirm the older
Kernel supports the current schema for writing and the required features.
Back up current work, preflight with the older build where available and
reopen the same path.

E. **Incompatible rollback.** Retain current work. Use the capable Kernel
to verify and restore the old snapshot to a fresh directory. Check it with
the old build before switching the active path. Changes since backup stay
in the newer workspace. No automatic merge occurs.

F. **Future workspace.** Stop on NewerSchemaUnsupported, including when an
older application sees a newer file after rollback. Locate a compatible
build or follow E. Never edit version pragmas to force an open.
