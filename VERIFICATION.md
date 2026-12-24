# Update compatibility verification

Linux x86-64, SQLite 3.46.1, ICU 76.1, nlohmann_json 3.11.3. Fresh
Debug and Release shared build trees and a Release static tree. Final
source edits were rebuilt before testing. All three CTest targets
(kernel_contract, kernel_hardening, kernel_integrity) and the separately
installed C consumer passed in each. The public header is unchanged.
The Release shared library exports the six original hasu_ functions.

Debug static AddressSanitizer, UndefinedBehaviorSanitizer and float-cast
overflow instrumentation passed all three tests with leak detection and
halt-on-UB enabled. A separately linked instrumented C consumer passed
the preflight, backup, verification, restore and migration workflow.
A separate Debug static ThreadSanitizer build passed all three CTest targets.

Both shared builds passed the published operation replay (79), advanced
tests (19), races, independent oracles, interop, recovery and update matrix.
Release hardening stress passed 10,000 inputs each for arrays, nested
banks, JSON Lines and CSV. Only synthetic fixtures were used.

Historical libraries were built from e7278a1, 6ff12c5, 24ce484 and d88ea14
in schema order. Tests cover SQLite integrity and foreign keys, export
equality, history, revision and scoring continuity, rollback rejection,
schema 4 reopening, WAL snapshots, competing writers, damaged index pages,
missing structures, malformed metadata, interrupted migration, backup and
restore, precommit exits and cancellation checkpoints. Storage pressure
was simulated using SQLite page limits and a capacity request. Permissions
were tested with mode bits. No actual volume exhaustion, read-only mount,
power-cut test, arbitrary VFS fault sweep, Windows or macOS run was made.

For reproduction build the candidate with BUILD_SHARED_LIBS=ON and run
`tests/interop.py` with the four historical libraries then the candidate.
Run `tests/update.py` with candidate first then all four, and
`tests/recovery.py` with candidate then schemas 1–3. The broader
`tests/verify_candidate.sh` includes these commands. Run the installed
consumer with `cmake -Dbuild=<build-dir> -Dconfig=Release -P tests/portable.cmake`.

## Update benchmark

Run `python3 -B tests/update_benchmark.py candidate.so schema3.so`.
Each size uses a fresh process, batches of synthetic Unicode records with
large IDs, one revision and schedule per 100 questions, and at least one
ten-response examination per 10,000. Collections are added after migration
because schema 3 has no study_set. Times below are wall milliseconds,
including Python ABI overhead. Discovery and preflight average 100 calls,
reopen averages ten. Other timings are single observations. History uses
the explicit schema 4 verification path. Cancel measures the interval from
the first positive page callback requesting cancellation to ABI return.

| rows | capabilities | preflight | initialize | migration | reopen | history | backup | verify | restore | cancel |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 | 0.073 | 0.439 | 2.906 | 3.806 | 0.384 | 1.459 | 3.283 | 1.558 | 4.095 | 0.244 |
| 1000 | 0.069 | 0.389 | 2.622 | 18.653 | 0.372 | 8.753 | 11.519 | 9.078 | 20.27 | 0.211 |
| 10000 | 0.081 | 0.386 | 3.135 | 176.115 | 0.393 | 88.542 | 102.238 | 88.445 | 190.811 | 0.211 |
| 50000 | 0.072 | 0.389 | 4.3 | 889.412 | 0.372 | 452.313 | 485.333 | 448.214 | 916.772 | 0.231 |
| 100000 | 0.069 | 0.407 | 2.564 | 1786.289 | 0.375 | 891.54 | 990.909 | 899.661 | 1897.912 | 0.297 |

| rows | growth | bytes | temp | rssKiB |
| ---: | ---: | ---: | ---: | ---: |
| 100 | 16384 | 122880 | 0 | 25592 |
| 1000 | 28672 | 409600 | 409600 | 25508 |
| 10000 | 118784 | 3260416 | 3260416 | 27204 |
| 50000 | 561152 | 16109568 | 16110592 | 27932 |
| 100000 | 1179648 | 32415744 | 32416768 | 28048 |

Growth is migration file growth in bytes. Bytes is the published SQLite
file size excluding its manifest. Temp samples visible journal, WAL, SHM
and staging files every 5 ms in the fixture directory. Short-lived files
and external SQLite scratch storage can be missed. Zero means no sample
caught the file. RSS is whole-process peak KiB including Python, historical
library and fixture creation. Host load varied during the run. These
measurements do not establish latency or space guarantees.

# Historical refinement verification

The tested engine and C/C++ tests are at 634caee4a510692139b229114ec0b164a6844369,
built from f7ad1116af7680b9d96adba1ea81123f2bb32383. Later documentation
changes do not change the library. All tests
below were local on Linux x86-64. The public header and ABI 1 symbol set
match the baseline. No Desktop, Motion, platform UI or real user files
were used.

| Clean build | C contract | C++ hardening | C++ integrity | Installed C consumer |
| --- | --- | --- | --- | --- |
| Debug static | Pass | Pass | Pass | Pass |
| Debug shared | Pass | Pass | Pass | Pass |
| Release static | Pass | Pass | Pass | Pass |
| Release shared | Pass | Pass | Pass | Pass |
| Debug static with ASan, UBSan, float-cast-overflow and leak detection | Pass | Pass | Pass | Not run |
| Separate Debug static with TSan | Pass | Pass | Pass | Not run |

The four regular builds used GCC 14.2 and -Wall -Wextra -Wpedantic. No
compiler warnings were emitted. The installed C project tested initialization,
an empty bank, import, paging, examination generation, submission, historical
review, export and cleanup. nm -D confirmed the six ABI entry points.
The header is unchanged. ldd showed SQLite, ICU and system runtime libraries.
No GUI stack was loaded.

The Release shared and ASan/UBSan Debug static stress runs passed array JSON,
nested JSON, JSON Lines and CSV at 10,000 records each. They check cancellation, repeated round trips,
scoring, reopening, analytics and SQLite integrity. The array case exercises
a 10,000-member set, rejection of a larger replacement and cancellation
during a no-match Unicode scan. [Measurements](BENCHMARKS.md) extend to
100,000 records per run.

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

## Additional integrity checks

- The storage tests hold an independent SQLite write lock through the busy
  timeout, force a failing update trigger, exhaust completion_order and
  corrupt a snapshot row reference. Every failed submission leaves history
  unchanged. The original exam can be submitted after the cause is removed.
  The migration fixtures reject duplicate keys, embedded NULs and nonobject
  source records. Cross-binary tests verify indexes, foreign-key declarations,
  foreign_key_check and integrity_check on the upgraded database.
- Tests compare 128 manual allocation configurations with an independent
  group-first oracle using seed 20261222. They include missing keys,
  overlapping classifications, zero quotas and shortages. A separate oracle
  compares twelve 120-item submissions using seed 71, including perfect,
  negative, blank and exact-zero scores. All 16 subsets of a four-choice
  partial-credit item are checked. Repeated completion is rejected.
- Imports are cancelled before parsing, between parser polls, during
  persistence and at the final record. A worker test synchronizes with
  another thread requesting shutdown, waits for cancellation, joins and
  closes the handle. It checks the callback thread and notification counts.
  Independent-handle races exercise opening, writes and competing submissions.
  TSan instrumented the test and Kernel code. Prebuilt third-party libraries
  were not rebuilt with instrumentation. Concurrent close and dangling
  pointers are outside the contract.
- tests/integrity.cpp mutates a fixed corpus of choice JSON, nested numerical
  JSON, JSON Lines, quoted CSV and nested metadata. Seed 30271 generates
  1,000 cases with one to four insertions, deletions or byte substitutions.
  Preview and import agreed on 73 accepted and 927 invalid cases. Accepted
  records were exported and re-imported. Rejections left an empty workspace.
  Measured mutation-loop times were 227 ms in Release shared, 365 ms in
  Debug shared, 1,775 ms under ASan/UBSan and 1,726 ms under TSan. The
  bounded run revealed no additional failures. It is neither exhaustive
  fuzzing nor a security certification. Separate reproductions caught
  oversized-ID rounding, invalid answer fallback, truncated answer lists
  and blank-only fill eligibility. Regression tests cover those cases.

## Portability boundaries

Tests ran on Linux x86-64. Windows, macOS and 32-bit targets remain
unverified. The public API uses UTF-8 NUL-terminated strings, fixed-width
statuses and library-owned allocation. Free through the same binary,
especially across Windows runtime boundaries. Future platform testing
should include Unicode filenames, filesystem permissions, destination
collisions, shared symbol exports and installed C linkage. CRLF, embedded
newlines and Unicode records are covered. Delimiter recognition uses
the classic locale. Decimal grading uses from_chars and ICU root casing.
An additional Linux smoke check used four separate processes and a UTF-8
filename with Japanese and accented characters. The first saved a draft,
the second edited and deleted the source rows and changed the draft, the
third finished it, and the fourth checked history and analytics. Both
questions scored correctly against the original snapshot. LC_ALL settings
were C and C.utf8. No broader locale matrix or host filesystem crash test
was run.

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
flags="-fsanitize=thread -fno-omit-frame-pointer"
cmake -B build-tsan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_SHARED_LIBS=OFF \
    "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags" -DCMAKE_EXE_LINKER_FLAGS=-no-pie
cmake --build build-tsan -j2
TSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-tsan --output-on-failure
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
| CANDIDATE | 634caee4a510692139b229114ec0b164a6844369 | 4 |

```sh
python3 tests/interop.py "$V1" "$V2" "$V3" "$DESKTOP_PIN" "$CANDIDATE"
```

Passed with all five binaries. Files written by the schema 1 and schema 3
builds preserved export, history, open snapshots and schema 3 revisions
through migration. Both older binaries rejected the resulting files.
The schema 2 binary created the workspace and later opened its unmigrated backup. It rejected the upgraded
source with HASU_CONFLICT. The Desktop baseline read schema 4 history and
membership, started another exam and deleted a row. The candidate then
resumed a draft created before those changes and graded its original items.
This establishes Kernel interoperability for the tested sequence. Desktop
worker integration remains an independent acceptance gate.

## Next-generation branch checks

Linux x86-64, GCC 14.2, exact dependencies. Repeat each Debug and
Release configuration with shared ON and OFF in separate empty folders.

```sh
cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build build -j3
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/stage"
cmake -G Ninja -S tests/consumer -B client -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PWD/stage"
cmake --build client
ctest --test-dir client --output-on-failure
build/kernel_hardening --stress
```

All four passed 3/3 and installed C 1/1. Release shared stress passed
four formats of 10000 records. Debug static BUILD_TESTING=OFF also built.
The extended historical harness ran against e7278a1, 6ff12c5, 24ce484,
d88ea14 and Release shared in that order. On Linux it exits a child
process from the final bulk callback and races two writers using pipes.
This tests process failure, with no simulation of power loss.

```sh
flags="-fsanitize=address,undefined,float-cast-overflow -fno-omit-frame-pointer -g1"
cmake -G Ninja -S . -B san -DCMAKE_BUILD_TYPE=Debug "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags" -DCMAKE_EXE_LINKER_FLAGS=-no-pie
cmake --build san -j2
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir san --output-on-failure
g++ -std=c++20 -Iinclude -fsanitize=address,undefined,float-cast-overflow -fno-omit-frame-pointer -no-pie tests/mutate_requests.cpp san/libhasu_kernel.a -lsqlite3 -licuuc -o san/mutate
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 san/mutate
```

Sanitized CTest passed 3/3. Import mutation seed 30271 took 1678 ms
for 1000 cases. New request mutation seed 9461 took 2127 ms for 5000
cases with 1621 OK statuses including diagnostic reports. No findings.
This bounded campaign checks ABI status and buffer handling. It cannot
establish semantic correctness for every mutated input. System SQLite
and ICU binaries were uninstrumented.

Separate Debug static ThreadSanitizer CTest passed 3/3 in 39.65 s using
the same sanitizer commands with a fresh directory and
`-fsanitize=thread -fno-omit-frame-pointer -g1` for both languages,
`-no-pie` for executable linking. No native ARM64, Windows or macOS
run was performed for this branch.

## Expanded candidate at 2e82499

Run the following from the project root with the historical libraries
built as above. The shell script collects the individual Linux commands
into one reproducible run, leaving its build directory for inspection.

```sh
sh tests/verify_candidate.sh "$schema1" "$schema2" "$schema3" "$desktop"
```

Use e7278a1, 6ff12c5, 24ce484 and d88ea14 respectively. On Linux x86-64
with GCC 14.2 the four clean configurations were first run at 8bc52c8.
After the history changes each affected target was rebuilt in those trees.
Debug and Release, each static and shared, passed CTest 3/3 and installed
C consumer 1/1 with no warnings under -Wall -Wextra -Wpedantic. Both shared
builds checked 75 wire examples, 19 focused tests, eight synchronized
writer races and reader/backup isolation. Release shared passed stress
with 10000 records in each of four formats. The independent oracle ran
under LC_ALL=C with 1130 rational allocations, 125 generated overlapping
cases, a 100-session sequence, numerical boundaries and 20 schedule checks.
The separate design model passed. These results are from the individual
commands. The consolidated shell wrapper was syntax checked separately.

The embedded C test passed and the library-only build exposed the six
hasu_ functions. Runtime dependencies were SQLite, ICU uc/data and system
C/C++ runtime libraries. The historical binary sequence, downgrade checks,
bulk write contention and rollback passed. recovery.py passed commit
interruptions, migration retry for all three historical schemas, failed
finish recovery, page limit, interrupted copy, collision and permission
checks. These are controlled process failures on disposable workspaces.
They do not establish power-loss durability or simulate every disk fault.

For other native toolchains, configure the pinned dependencies and a fresh
tree with testing enabled. Run `cmake -Dbuild=build -Dconfig=Release -P
tests/portable.cmake` with the same generator and architecture defaults
for the consumer. Repeat for static, shared and Debug. This stages and
tests an installed C application under a path with Unicode and spaces.
Linux Release shared passed with LC_ALL=C.UTF-8. Windows, macOS and
Linux ARM64 require their own native runs. Verify filesystem link support
and backup behavior independently on each deployment target.

### Instrumented verification

Separate Debug static builds passed 3/3 with address, undefined and
float-cast-overflow instrumentation plus leak detection (33.36 seconds)
and 3/3 with thread instrumentation (37.70 seconds). See
[the script](tests/verify_candidate.sh) for all compiler, linker and
runtime flags. System SQLite, ICU and other prebuilt libraries were
uninstrumented. No sanitizer report occurred.

| Address/undefined corpus | Seed | Cases | Observation | Duration ms |
|---|---:|---:|---|---:|
| Import mutations | 30271 | 1000 | 73 accepted | 1526 |
| Request operations | 9461 | 10000 | 1851 OK including diagnostic reports | 2942 |
| Stored snapshots | 981733 | 1000 | 949 storage rejections | 3037 |

Mutations can leave valid input or alter opaque data. Acceptance counts
are descriptive. The bounded campaign provides no exhaustive guarantee.
