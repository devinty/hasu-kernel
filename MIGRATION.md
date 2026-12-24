# Workspace migration

Use a separate memory handle. Stop all writers and keep them stopped
through verification. Run [preflight](COMPATIBILITY.md), then create and
verify a [complete backup](BACKUP.md) before an upgrade. Desktop enforces
this requirement. ABI 1 `hasu_open` retains automatic migration and cannot
enforce external snapshot retention.

Call `workspace.migrate` with `{"path":"study.sqlite"}`. It requires an
existing writable Hasu file. A successful schema 2 example follows.

```json
{"sourceSchema":2,"targetSchema":4,"steps":[3,4],"verified":true,"recovery":"none","preserved":{"question":12,"session":3,"review":4,"profile":1,"concept":0}}
```

Steps are logical changes within one BEGIN IMMEDIATE transaction.
No intermediate schema is committed. A current workspace returns an empty
step list after full verification. Newly created workspaces start empty.

| Step | Change and preservation rule |
| --- | --- |
| 1 to 2 | Add completion_order and chronology indexes. Completed sessions use session IDs to resolve legacy timestamp ties. Open sessions retain NULL. Stored marks and responses stay intact. |
| 2 to 3 | Add initial revision 1, an empty archive and virtual projection fields with indexes. No reimport or question rewrite. |
| 3 to 4 | Add deleted with default 0, ordered study sets and active and due indexes. Existing archives and development evidence and calibration tables remain in place. Derived caches can be stale. |

Before and after a legacy upgrade Kernel checks SQLite integrity, references,
JSON structure, session lengths and states, and counts source tables.
Observed counts include deleted rows. The migration does not replay exams,
normalize payloads, rewrite schedules or renumber IDs. Legacy triggers are
unsupported because they can change records during the completion update.
Schema 4 ordinary opens retain the lightweight layout check.

Callbacks receive milestones 0 through 4 with total 4 and may receive
(0,0) while SQLite runs. Cancel by returning nonzero, even at the final
precommit milestone. On failure inspect the [ABI error](API.md), keep the
verified backup, and repeat preflight. A cancelled upgrade can return

```json
{"sourceSchema":2,"targetSchema":4,"steps":[],"verified":false,"recovery":"retain source and backup, repeat preflight before retry","status":"Cancelled","reason":"operation cancelled"}
```

After interruption or loss of a response near commit, determine the actual
schema again. Do not rely on progress as a commit record. Never lower
user_version. Rollback to an incompatible reader requires restoring a
compatible snapshot separately.
