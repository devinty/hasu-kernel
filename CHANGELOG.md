# Changelog

## Unreleased · ABI 1 · schema 2

### Release audit

- **High** — Unchecked conversions could select a different session or
  overflow on malformed input. Identifiers and scheduling counters now
  require integer values in range. Blank numerical answers no longer earn
  credit for zero. Nonfinite totals cannot be persisted as JSON null.
- **High** — Missing or malformed stored JSON and mismatched session arrays
  could lead to invalid reads. The kernel checks lengths before use and
  verifies required columns before committing an upgrade. Tests cover
  rollback, retry and simultaneous submissions through independent handles.
- **Medium** — Duplicate JSON keys, excessive nesting and unsatisfiable
  all-zero weighted allocations now fail explicitly. CSV import preserves
  trailing spaces in the last cell. Review state stays within reusable bounds.
- **Medium** — Analytics streams attempts. Ordinary selection stops when
  filled, and grouped selection tracks consumed IDs in a set. Collection
  context extraction avoids copying the entire bank.
- **Build** — CI covers static and shared Debug and Release builds, installed
  C consumers, and a separate sanitizer build with float conversion checks.

### Compatibility and release gates

No new C symbols, dependencies or schema migration. Schema 1 upgrades
transactionally to schema 2. Schema 2 stays in place. The independent
schema 3 development branch is outside this release line. Do not open
schema 3 workspaces with this build or manually lower their version.

Review [API changes](API.md#integration-candidate-clarifications) with
Desktop before merging. Test existing workspaces, cancellation, whitespace
answers and stricter validation against the pinned commit. Existing clients
using valid requests need no source changes. Keep the stable tag pending
cross-repository validation and release version selection.

Full-bank JSON responses and grouped selection can still consume substantial
memory. Schema checks do not establish the semantic validity of every
stored record. The kernel does not repair corrupt files or provide a full
workspace interchange format. Dependency versions are exact, while the
CI base image and compiler packages can change over time.
