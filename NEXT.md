# Development checkpoint

Base 174baefca2575b227e4f21eaeb7bbce4a3f4ce3f incorporates 9444102.
Keep ABI 1, schema 4, existing read tokens, source records and immutable snapshots.
Baseline Release shared CTest passed 3/3. Mixed 100k start 3.394 ms.
Current limitations include greedy overlap starvation, full payload browsing
and no filter binding on legacy browse tokens. Preserve legacy behavior.
Sequence after discovery is summary/detail, diagnostics, atomic edits,
optimal allocation, hierarchical evidence and compatibility tests.
Full matrix and later priorities remain open.
Discovery passed Debug shared kernel_integrity. Next implement projection-only pages.
Debug shared integrity passed compact pagination, changed filter/position, stale revision, UTF-8 and hidden detail. Next inspect imports.
Inspection initial tests passed Debug shared (JSON, CSV, JSONL, invalid rows, cap, privacy). Remaining gaps include alias, marking and context diagnostics. Next atomic edits.
Bulk Debug shared integrity passed 1000 rows, stale apply/undo and final cancellation. Next opt-in maximum matching.
Maximum matching passed 64 quota triples against 256 exhaustive assignments each, seeded and unseeded runs. Next classification evidence.
Hierarchy passed Debug shared CTest 3/3, 10/11 versus 1/2 and reclassification. Historical harness passed e7278a1, 6ff12c5, 24ce484, d88ea14. Next extend P0 edge coverage and verify build matrix.
Focused resolver and seed validation tests passed. Next clean build, packaging and sanitizer checks.
Installed external C workflow passed Release shared and Debug static. Extended tests/interop.py passed historical binaries, old completion after new maximum allocation, rollback on process exit and competing bulk writers. Continue final matrix.
Four builds, packaged C, stress, tests-disabled, ASan/UBSan/float-cast-overflow/LSan and 6000 mutations passed. Next TSan and mixed measurements.
