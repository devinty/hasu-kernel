# Desktop workflow audit

The [Desktop integration baseline](https://github.com/devinty/hasu/blob/main/INTEGRATION.md)
pins Kernel 9af531c. Its bank adapter loads every original record. The release
candidate lacks mutation, set membership, due retrieval and historical item
review. [API.md](API.md#desktop-workflow-candidate) describes the proposed
worker contracts. Priorities reflect how often a missing operation blocks an
entire task and how much user data is at risk.

| Priority | Workflow and limitation | Candidate change | Remaining gap |
| --- | --- | --- | --- |
| P0 | Correct errors without losing source metadata or changing past scores | Revision checks, preserved context, undo through revision history, reversible removal | Bulk editing and field-level diagnostics |
| P0 | Find questions without loading the bank | Cursor pages, indexed classification and prefix filters, literal substring and set filters | Unicode search across choices and explanations, facet counts |
| P0 | Reuse a curated selection independently of a scoring profile | Named ordered sets and exact-row practice | Concurrent set edit detection, folders and dynamic sets |
| P0 | Understand a score and retry mistakes after the bank changes | Completed snapshot review and ordered retry using current content | Explanation snapshots and audited manual grading of pending answers |
| P1 | Browse past attempts and compare weak areas | Bounded recent results and time-windowed snapshot breakdowns | Analytics and adaptive ranking still scan history. Measure before caching |
| P1 | Study scheduled material without tracking due dates in Desktop | Indexed due queue and explicit SM-2 ratings | New-card budgets, postponement and handling stale ratings across devices |
| P1 | Configure a reproducible exam | Exact-row practice complements existing quotas, profiles and marking | Greedy overlapping groups can underfill. Add availability previews, seeded selection, checkpoints and timing with parity fixtures |
| P1 | Keep large workspaces responsive | Paged bank and history reads, direct row lookups | Full export, duplicate lookup and grouped selection still materialize large data. Measure latency, peak memory and migration time on representative banks |

## Desktop review before merge

1. Establish a green baseline on Desktop's existing immutable dependency pin.
   Test this branch via HASU_KERNEL_SOURCE with an isolated copy of a workspace.
   Older kernels reject upgraded files. Keep a closed backup.
2. Keep the ABI check and serialized KernelWorker lifecycle. Probe question.page
   on an empty workspace before enabling the browser. HASU_NOT_FOUND means
   legacy browsing. The separate schema 3 branch also offers paging, so
   verify study.list and attempt.page independently. Never emulate writes.
3. Exercise paging, cancelled edits, stale revisions from another handle,
   delete and restore, set order, open-session answer isolation, retry,
   date boundaries and due refresh across restart. Reject stale job results.
   Confirm Desktop preserves ordered choice dictionaries and unknown fields.
4. Review statuses, callback behavior and migration with Desktop. Pin the
   reviewed immutable commit only after owner approval and integration tests.
   Keep full workspace interchange and verified restore as a separate project.
