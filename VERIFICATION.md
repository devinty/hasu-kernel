# Refinement verification

The tested engine and C/C++ tests are at 7457a61a7b32a5504d9068a18b804ea4546c2480,
built from d88ea14db58c57c1a82daa4aadc81b6a58b79e07. Later documentation
and the separate Python interop driver do not change the library. All tests
below were local on Linux x86-64. The public header and ABI 1 symbol set
match the baseline. No Desktop, Motion, platform UI or real user files
were used.

| Build | C contract | C++ hardening | Installed C consumer |
| --- | --- | --- | --- |
| Debug static | Pass | Pass | Pass |
| Debug shared | Pass | Pass | Pass |
| Release static | Pass | Pass | Pass |
| Release shared | Pass | Pass | Pass |
| Debug static with ASan, UBSan, float-cast-overflow and leak detection | Pass | Pass | Not run |

The Release shared and sanitized Debug static stress tests passed array JSON, nested JSON, JSON Lines
and CSV at 10,000 records each. It checks cancellation, repeated round trips,
scoring, reopening, analytics and SQLite integrity. The array case exercises
a 10,000-member set, rejection of a larger replacement and cancellation
during a no-match Unicode scan. [Measurements](BENCHMARKS.md) extend to
50,000 records per run.

## Data safety and domain gates

- Synthetic schema 1, 2, 3 and 4 fixtures preserve row IDs, source metadata,
  dictionary order, profiles, open exams, responses, states, results,
  timestamps, review schedules and links. Archived revisions are exercised
  from schema 3, deleted rows and ordered sets from schema 4. The synthetic
  schema 3 fixture covers the relevant layout without the optional branch
  caches. Schema 1 uses reconstructed ID order for timestamp ties.
- Failure cases include incorrect application ID, unrelated SQLite files,
  missing tables, future versions, invalid stored JSON, read-only permission
  masks, concurrent opening and failed DDL. A test-only SQLite connection
  hook limits page count to force a full database and a second hook interrupts
  index creation. Both leave schema 2 intact, pass integrity checks and permit
  later migration. This simulates SQLite failures. Power loss and actual
  host disk exhaustion were not tested.
- Backup cancellation, destination collision, restoration and a live WAL
  commit after snapshot acquisition are covered. The writer's later profile
  is absent from the copy and present in the source.
- Assessment checks include multiple and single selection, true/false,
  exact-zero tolerance, Unicode fill, penalties, partial credit, descriptive
  pending, checked blanks, malformed and duplicate selections, seeded order,
  group shortfalls, restart from draft, stale saves and competing submissions.
  Historical review uses stored projections and keys after edit and deletion.
- Analytics cases cover repeated rows, clock reversal, timestamp ties,
  half-open UTC windows, deleted rows, no evidence and due equality.
  See [integration limits](ROADMAP.md) before deployment.

## Commands

Run the build and installed consumer steps in [README](README.md) in four
clean directories. Use both BUILD_SHARED_LIBS settings, Debug and Release,
and two build jobs. The sanitizer run used the following commands.

```sh
flags="-fsanitize=address,undefined,float-cast-overflow -fno-omit-frame-pointer"
cmake -B build-san -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_SHARED_LIBS=OFF \
    "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags" -DCMAKE_EXE_LINKER_FLAGS=-no-pie
cmake --build build-san -j2
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-san --output-on-failure
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 ./build-san/kernel_hardening --stress
```

## Cross-binary compatibility

Build shared Release libraries in separate directories. Set the shell
variables below to the full paths of the respective libraries.

| Variable | Commit | Workspace version |
| --- | --- | --- |
| V1 | e7278a184028096942477f0053b20ef57ed4c918 | 1 |
| V2 | 6ff12c57272261cdb864cec1e64bd4885c885bdb | 2 |
| V3 | 24ce48432129c61d4fc1f32ebd3b7d474ce64cc6 | 3 |
| DESKTOP_PIN | d88ea14db58c57c1a82daa4aadc81b6a58b79e07 | 4 |
| CANDIDATE | 7457a61a7b32a5504d9068a18b804ea4546c2480 | 4 |

```sh
python3 tests/interop.py "$V1" "$V2" "$V3" "$DESKTOP_PIN" "$CANDIDATE"
```

Passed with all five binaries. Files written by the schema 1 and schema 3
builds preserved export, history, open snapshots and schema 3 revisions
through migration. Both older binaries rejected the resulting files.
The schema 2 binary created the
workspace and later opened its unmigrated backup. It rejected the upgraded
source with HASU_CONFLICT. The Desktop baseline read schema 4 history and
membership, started another exam and deleted a row. The candidate then
resumed a draft created before those changes and graded its original items.
This establishes Kernel interoperability for the tested sequence. Desktop
worker integration remains an independent acceptance gate.
