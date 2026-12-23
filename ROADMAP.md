# Desktop handoff and engine backlog

## Current gates

The schema 4 development branch implements compact browsing, import
inspection, guarded bulk changes, matching, hierarchical and comparative
evidence, exact groups, local practice planning, scoring review and
workspace checks. See [checkpoint](NEXT.md), [contracts](API.md) and
[verification](VERIFICATION.md) for scope and limits.

1. Run the installed native consumer on each target platform. Exercise
   backup publication and restart on the target filesystem. Keep existing
   frontend pins until their independent workflow checks pass.
2. Profile sparse scans and long histories on target devices. Keep the
   original session data authoritative. Benchmark any proposed index
   against older schema 4 writers and cancellation before adoption.
3. Review the [separate designs](EVOLUTION.md) before implementing
   persistent grading, dynamic sets, enforced deadlines or interchange.

## Historical baseline and original gap analysis

The following records the earlier work plan. See the current gates above.

Desktop's integration target remains **d88ea14db58c57c1a82daa4aadc81b6a58b79e07**.
Keep its [workflow contracts](API.md#desktop-workflow-candidate) as the
baseline. The [refinement contracts](REFINEMENT.md) are an independent
candidate on refinement/engine-integrity. No Desktop or Motion pin change
is part of this work. Do not infer capabilities from the unchanged ABI or
alpha release string.

## Hardening candidate after f7ad111

The tested engine commit is `634caee4a510692139b229114ec0b164a6844369`.
The published branch tip adds documentation. ABI 1 and schema 4 still apply.
Keep the reviewed Desktop pin until cross-repository acceptance. There is no
required change to C declarations, releases of buffers or existing calls.
Adopt the optional eligible filter only on a verified build. Older versions
ignore it. Compare unresolved records in import preview, preserve large
external IDs as strings and handle cancellation during parsing. Consume
status codes rather than matching error text. Review [source and grading
rules](API.md#source-and-assessment-integrity) and [verification](VERIFICATION.md)
before rollout.

## P0 integration gates

| Step | Desktop action | Acceptance case |
| --- | --- | --- |
| 1 | Confirm the pinned baseline. Use HASU_KERNEL_SOURCE with an isolated copy for candidate tests. Keep one worker per serialized handle. | C ABI 1 check, original import, scoring, ownership, callback cancellation and restart tests remain green |
| 2 | Before normal open, use a temporary memory handle and [inspect and backup](REFINEMENT.md#protect-a-workspace-before-opening). | Unknown format or failed copy never triggers automatic open. A restored copy contains history, profiles, schedules, links and open sessions. Confirm schema before migration |
| 3 | Add import preview, Unicode browse, facets and field patches. Keep question.page for indexed prompt prefixes. | Preserve ordered dictionaries, source IDs, unknown fields and inherited labels. Restart cursors after changes. Surface conflicts to the editor. Verify trash, undo and cancellation |
| 4 | Fetch study.read before editing. Use guarded create/replace/remove. Keep profile settings separate. | Two handles cannot overwrite the same stale selection. Empty sets survive. Deleted members can be located and restored. Removing a set leaves questions intact |
| 5 | Preview allocation before starting. List open IDs, resume the selected session, checkpoint full drafts and finish the matching revision. | A restart after bank edits restores the original order and choices, elapsed time and answers. No keys appear in learner questions. A stale save or duplicate submit conflicts |
| 6 | Render exam.review from stored results and snapshot items. Offer separate retries for wrong and blank rows via exam.practice. | Prior scores stay fixed. Retrying uses current eligible content. Skipped flags survive review. Pending essays remain ungraded |

Use a reviewed immutable commit after cross-repository testing and owner
approval. Keep the existing dependency if the candidate operations are
unavailable. HASU_NOT_FOUND for a missing record alone cannot diagnose an
unsupported operation. A safe probe on an empty workspace is exam.open with
an empty object. Keep all calls off the presentation thread and discard stale
job results. Never write the workspace from a frontend.

## P1 integration and remaining work

- Use exam.drawPreview and exam.draw for seeded selection and unseen-only
  practice. Show allocation shortfalls in group order. Greedy overlapping
  quotas can still fail despite another feasible assignment. A global solver
  would require a separately specified selection policy and parity tests.
- Show learning.evidence alongside time-windowed learning.breakdown. Identify
  weak and strong topics through counts and explicit learner-selected criteria.
  Use review.workload and review.due to plan practice. No new-card budget,
  automated recommendations, stale-rating protection or predicted score.
- Enforced deadlines need pause, clock-change, offline and accommodation
  rules. Current elapsed time is client supplied. Manual grading after
  submission needs an append-only decision history, conflict rules and a
  policy for reporting revised results. Original pending attempts are immutable.
- Bulk writes need a transaction-wide selection snapshot and per-row
  conflict reporting. Keep edits single-row until cancellation and undo for
  the entire batch are defined. Also pending are dynamic sets, folders,
  explanation snapshots and structured field-by-field validation diagnostics.
- Benchmark long histories before materializing aggregates. Current analytics
  scans completed attempts. Adaptive selection retains matching
  candidates. Unicode search scans candidates. Import parsing and full output
  buffers remain proportional to input or output size. See [measurements](BENCHMARKS.md).
- Exercise crash recovery under real filesystem failures, backup restore on
  supported target platforms and compatibility with authorized legacy files.
  Synthetic fixtures do not establish portability or resilience to every
  source of corruption. Keep full cross-version interchange separate.
