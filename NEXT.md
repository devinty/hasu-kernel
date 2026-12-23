# Development checkpoint

**Verified scope** — Linux x86-64 schema 4 development branch
`feature/next-gen-kernel`. Runtime source at
`2e824994424df8dfd172af7d5cf6a83648a13551`. ABI 1, six C entry points,
MIT, 0.1.0-alpha.1 and exact dependency pins unchanged.

Started clean on refinement/engine-integrity at 9444102. Fetched
main 174baefca2575b227e4f21eaeb7bbce4a3f4ce3f already included it.
That baseline had atomic imports, revisions, ordered sets, snapshot exams,
drafts, greedy and seeded draws, SM-2, evidence and backup. The feature
branch started there. Upstream subsequently merged through e26000a in
1b69a86. This branch has not merged main or changed frontend pins.

## Results and next steps

- Greedy starvation reproduced. The compatible opt-in maximum policy
  passed exhaustive small assignments. Ordinary greedy behavior stays.
- Import warnings, summary cursors, compound queries, duplicate conflicts,
  1000-row guarded edits, cancellation and inverse changes are covered.
- Repeated accuracy 10/11 and latest unique 1/2 remain distinct. Snapshot
  paths, comparisons, retrospective groups, plans and guarded ratings
  have independent fixtures.
- Invalid persisted drafts, schedules and completion orders fail safely.
  Backup publication refuses late collisions. Process interruption and
  schema 1–4 interoperability passed against synthetic historical data.
- See [verification](VERIFICATION.md) and [measurements](BENCHMARKS.md).
  Use [wire examples](examples.jsonl) and [adoption](REFINEMENT.md#consumer-adoption)
  before integrating. Keep schema-sensitive changes in [design review](EVOLUTION.md).

Next run `cmake -Dbuild=build -Dconfig=Release -P tests/portable.cmake`
on native ARM64 Linux, macOS and Windows after configuring a fresh
Release tree with the pinned libraries. Test backup publication on the
target filesystem. Validate stale tokens, restart, cancellation and
recovery in each consumer independently. No physical power-loss guarantee.
Further work includes precise physical source locations in diagnostics,
profiling peak per-token allocation and target-device scan latency.

## Commits through the runtime candidate

- 4807596 Expose versioned ABI 1 capability discovery and baseline checkpoint
- 65a88cf Page compact projection summaries with guarded continuation and retrieve exact row detail
- d985b80 Inspect raw imports through shared parsing and validation with bounded findings
- e9de9ed Apply and reverse bounded explicit bulk selections in one revision transaction
- bc6610f Solve bounded overlapping quotas with deterministic maximum flow and exhaustive parity tests
- 674e8bd Separate repeated and unique grade evidence by historical classification path
- f87092a Diagnose ambiguity at resolution and reject unseeded history exclusions
- e26000a Exercise installed C workflows, cross-binary snapshots and process-level bulk isolation
- bdb949d Exercise malformed next-generation requests in a bounded sanitizer corpus
- 9c22c17 Measure mixed workloads and document schema 4 integration and remaining gates
- 1f3b5be Recover mixed inspection errors with bounded ordinal paths and exercise ABI edge cases
- 1f919d7 Share internal statement ownership and validated iteration across operation modules
- a0db9ae Group exact deliveries and conflicting keys with opt-in retrospective evidence
- f831a17 Compose classification, evidence and review filters with deterministic query pagination
- d06c590 Guard review ratings and edit ordered sets without losing hidden references
- ca7e582 Plan deterministic review and practice with evidence-backed recommendations
- da1b5d7 Reconcile scoring contributions and retrieve explanations from captured source revisions
- c3f9c80 Inspect structural and domain health without changing workspace data
- 6fba9c6 Isolate snapshot-based grouping before adding period comparisons
- 4e654ac Compare two UTC periods with sample sizes and explicit confidence evidence
- c9eb962 Allocate capped weighted blueprints and bind maximum previews to workspace generation
- 82f6653 Suggest bounded lexical candidates with overlap counts and review flags
- df0d90e Terminate child processes at SQLite commit and exercise recovery across legacy schemas
- 7b08ae0 Refuse late backup name collisions without replacing an existing file
- d0a7fad Synchronize process writers and verify WAL snapshot isolation
- 3aca2c7 Publish and replay a complete ABI operation registry with concrete wire examples
- e57a079 Prove backup and restore through an isolated installed C-only consumer
- 8bc52c8 Reject corrupt drafts and schedules before submission or rating
- 47b3e02 Exercise independent quota, history and numerical oracles and embedded C workflows in verification
- f1cd213 Mutate persisted snapshots and a broader request corpus under sanitizers
- 8e6a6b9 Specify gated grading and interchange designs with executable decision examples
- 2e82499 Use indexed completion order and reduce validated history allocations with measured workloads
