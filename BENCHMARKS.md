# Engine integrity measurements

Baseline **f7ad111** and candidate **634caee** use ABI 1, schema 4, shared
Release builds, GCC 14.2, SQLite 3.46.1, ICU 76.1 and nlohmann/json 3.11.3
in the same Linux x86-64 sandbox. Each value is the median of three runs,
alternating baseline and candidate. A separate run before implementation
established the initial baseline and is excluded from these medians.
The candidate also enabled compiler warning diagnostics.

## Mixed bank

Each cell shows baseline → candidate. A single value means both rounded
to the same result. Time is in milliseconds except where labeled. A dash
indicates no import, generation or submission for an empty workspace.

| Metric | 0 | 1 | 100 | 1,000 |
| --- | ---: | ---: | ---: | ---: |
| Create | 4.081 → 4.629 | 2.533 → 2.666 | 2.598 → 2.956 | 2.598 → 2.714 |
| Import | – | 0.994 → 1.107 | 2.953 → 2.966 | 20.793 → 20.995 |
| Rows/s | – | 1,006 → 903 | 33,864 → 33,715 | 48,093 → 47,630 |
| Reopen | 0.402 → 0.556 | 0.395 → 0.540 | 0.400 → 0.536 | 0.438 → 0.548 |
| Page | 0.089 → 0.091 | 0.144 → 0.140 | 0.333 → 0.335 | 0.390 → 0.376 |
| Page warm | 0.042 | 0.086 → 0.085 | 0.261 → 0.282 | 0.294 → 0.289 |
| Filter | 0.063 → 0.065 | 0.066 → 0.067 | 0.092 → 0.095 | 0.251 → 0.238 |
| Filter warm | 0.052 → 0.054 | 0.054 → 0.053 | 0.079 | 0.215 → 0.219 |
| Prefix | 0.068 → 0.066 | 0.121 → 0.145 | 0.116 → 0.089 | 0.098 → 0.097 |
| Prefix warm | 0.054 | 0.108 | 0.073 → 0.074 | 0.074 → 0.072 |
| Substring | 0.052 → 0.053 | 0.109 → 0.106 | 0.160 → 0.175 | 0.992 → 1.024 |
| Substring warm | 0.054 → 0.048 | 0.100 → 0.097 | 0.138 | 0.756 → 0.771 |
| Start | – | 1.122 → 1.316 | 1.699 → 1.808 | 1.662 → 1.796 |
| Start warm | – | 0.634 → 0.667 | 1.168 → 1.101 | 1.154 → 1.100 |
| Complete | – | 0.815 → 0.886 | 1.048 → 1.066 | 1.079 → 1.092 |
| Analytics | 0.052 → 0.051 | 0.230 → 0.236 | 0.907 → 0.967 | 0.894 → 0.945 |
| Grouped start | – | 1.352 → 1.565 | 2.184 → 1.777 | 6.679 → 1.838 |
| Export | 0.068 → 0.073 | 0.121 → 0.122 | 0.722 → 0.746 | 6.801 → 6.947 |
| Export warm | 0.038 | 0.079 → 0.098 | 0.657 → 0.688 | 6.245 → 6.329 |
| Import peak MiB | 23.7 | 24.1 → 24.0 | 24.0 | 24.2 → 24.4 |
| Group peak MiB | 23.6 → 23.7 | 23.9 → 24.0 | 24.8 → 25.0 | 24.9 → 25.0 |
| Export peak MiB | 23.8 → 24.0 | 23.9 | 23.9 → 24.0 | 24.2 → 24.1 |
| Query peak MiB | 23.9 → 24.0 | 24.0 → 23.9 | 24.9 → 25.0 | 24.9 → 25.0 |
| File bytes | 81,920 | 122,880 | 204,800 | 897,024 |

| Metric | 10,000 | 50,000 | 100,000 |
| --- | ---: | ---: | ---: |
| Create | 2.572 → 3.095 | 2.959 → 3.092 | 4.819 → 4.934 |
| Import | 258.911 → 266.570 | 1685.961 → 1689.637 | 3966.293 → 4026.164 |
| Rows/s | 38,623 → 37,514 | 29,657 → 29,592 | 25,212 → 24,838 |
| Reopen | 0.416 → 0.548 | 0.384 → 0.559 | 0.399 → 0.577 |
| Page | 0.414 → 0.373 | 0.365 → 0.369 | 0.375 → 0.402 |
| Page warm | 0.295 → 0.291 | 0.282 → 0.286 | 0.291 → 0.303 |
| Filter | 1.780 → 1.830 | 1.862 → 1.905 | 2.011 → 1.885 |
| Filter warm | 1.723 → 1.744 | 1.733 → 1.798 | 1.772 → 1.728 |
| Prefix | 0.102 → 0.096 | 0.098 → 0.099 | 0.098 |
| Prefix warm | 0.075 → 0.076 | 0.076 → 0.075 | 0.072 → 0.074 |
| Substring | 8.998 → 9.205 | 43.020 → 43.340 | 84.665 → 83.614 |
| Substring warm | 8.650 → 8.737 | 42.150 → 43.095 | 85.580 → 84.908 |
| Start | 1.764 → 1.871 | 2.290 → 2.388 | 3.377 → 3.321 |
| Start warm | 1.242 → 1.318 | 1.706 → 1.769 | 2.254 → 2.292 |
| Complete | 1.057 → 1.048 | 1.024 → 1.059 | 1.058 → 1.238 |
| Analytics | 0.900 → 1.050 | 0.937 → 0.942 | 0.910 → 0.972 |
| Grouped start | 64.821 → 1.887 | 319.595 → 2.690 | 649.124 → 3.430 |
| Export | 70.846 → 67.608 | 352.920 → 334.300 | 714.489 → 675.688 |
| Export warm | 68.468 → 66.418 | 348.210 → 329.170 | 704.000 → 673.239 |
| Import peak MiB | 44.1 → 42.9 | 131.8 → 117.3 | 241.4 → 209.7 |
| Group peak MiB | 37.7 → 25.0 | 90.7 → 25.0 | 157.1 → 24.9 |
| Export peak MiB | 31.7 → 27.3 | 60.0 → 41.3 | 96.4 → 59.1 |
| Query peak MiB | 24.9 → 25.0 | 25.0 → 25.1 | 25.0 → 24.9 |
| File bytes | 7,720,960 | 38,174,720 | 76,435,456 |

At 100,000 questions, first grouped startup fell from 649.124 ms to
3.430 ms. Peak memory for that process fell from 157.1 to 24.9 MiB.
The five quotas fill early in this interleaved fixture. Sparse or missing
groups may still scan the whole bank. Ordinary first startup was 3.377
versus 3.321 ms. The fourth start was 2.254 versus 2.292 ms. These small
differences do not establish an ordinary startup speedup.

Single-buffer export reduced the export process peak from 96.4 to 59.1 MiB.
Import peak fell from 241.4 to 209.7 MiB. Import duration rose by about
1.5% and the fourth submission took 1.238 ms versus 1.058 ms. Main file
size stayed unchanged at every size.

The separate 50,000-row uniform choice workload in tests/workload.py
measured schema 2 migration at 274.409 → 610.531 ms. The stricter checks
parse stored records to detect duplicate keys, truncation and malformed
session data. They run on migration and backup. Current schema opens avoid
this full scan. The same fixture measured 1.966 → 1.852 ms for ordinary
startup and 0.156 → 0.182 ms for a page call cancelled on its first result.
These are whole-call timings, not bounds on how quickly a large token or
SQLite lock wait can be interrupted.

## Interpretation

The [mixed benchmark](tests/mixed.py) cycles through single choice, multiple
choice with ordered dictionary, true/false, Unicode fill, numerical with
zero tolerance, descriptive and unkeyed items. Every hundredth prompt
includes 1,500 additional CJK characters. All records have a 160-byte
explanation, metadata, one exam, ten repeating sections and three shared
topic names. IDs are unique. Input generation is outside the timed call.

Create includes opening an empty database. The query, group and export
phases each run in a fresh process on the same temporary file. Reopen
measures the query process open. First calls have no preceding invocation
of that operation in the phase. Warm page, filter and search timings are
medians of five further calls. Warm start and complete report the fourth
30-question exam and its submission, or a single item at size one.
Analytics covers four completed blank submissions, or no attempts at
size zero. Grouped selection uses five section quotas of six in row order,
or one item at size one. Export warm is the second full export.
File bytes cover the main database after the last handle closes.

These are process-first and warm measurements. The OS filesystem cache
was not flushed. VmHWM includes Python, loaded libraries, SQLite and
phase-specific client buffers. A process peak does not demonstrate a leak.
Separate process peaks help distinguish retained selection candidates from
import and export buffers. No projection cache or new index was added.

The page uses an exclusive middle-row cursor and limit 25. Filter combines
section, topic and type. Searches target the final prompt by prefix or
numeric suffix using question.page. On a disposable 1,000-row fixture,
EXPLAIN QUERY PLAN chose question_type for combined filtering, question_prompt
and a temporary sort for prefix, and active_questions for substring.
Substring cost remains proportional to candidates. These timings do not
cover Unicode folding, eligibility filtering, sparse underfilled quotas,
adaptive history ranking or lengthy attempt histories.

## Reproduction

Build each checkout separately with the same Release flags and exact
dependency versions. Use the candidate scripts for both binaries.
Set BEFORE and AFTER to their respective full shared library paths.

```sh
for trial in 1 2 3; do
    for library in "$BEFORE" "$AFTER"; do
        for rows in 0 1 100 1000 10000 50000 100000; do
            python3 tests/mixed.py "$library" "$rows"
        done
        python3 tests/workload.py "$library" 50000
    done
done
```

The Python tools require Linux /proc. Divide peak KiB by 1,024 and compute
throughput as row count divided by median import seconds. Wall times reflect
this host and workload, with uncontrolled scheduling and cache variation.

## Earlier comparison of d88ea14 and 7457a61

Each cell is **d88ea14 → 7457a61**, in milliseconds unless labeled otherwise.
Medians of three fresh processes per size and build, alternating baseline
and candidate runs. The first standalone baseline run preceded the changes
and is excluded from this paired comparison. Both are shared Release builds
on the same Linux x86-64 sandbox with GCC 14.2, SQLite 3.46.1, ICU 76.1,
nlohmann/json 3.11.3 and Python 3.14.11. Each build used Ninja with two jobs.

| Measurement | 100 | 1,000 | 10,000 | 50,000 |
| --- | ---: | ---: | ---: | ---: |
| Create | 3.957 → 4.255 | 2.600 → 2.545 | 2.569 → 2.505 | 2.855 → 2.722 |
| Idle RSS in MiB | 21.6 → 21.7 | 21.5 → 21.5 | 21.5 → 21.6 | 21.6 → 21.6 |
| Import | 2.932 → 2.953 | 23.919 → 20.490 | 256.087 → 228.416 | 1696.990 → 1468.282 |
| Import rows/s | 34,106 → 33,864 | 41,808 → 48,804 | 39,049 → 43,780 | 29,464 → 34,053 |
| Migrate 2 to 4 | 2.105 → 2.286 | 5.981 → 6.624 | 48.970 → 57.656 | 242.853 → 288.427 |
| Reopen | 0.211 → 0.206 | 0.260 → 0.216 | 0.226 → 0.274 | 0.257 → 0.301 |
| Page | 0.190 → 0.189 | 0.389 → 0.368 | 0.380 → 0.397 | 0.380 → 0.414 |
| Prefix | 0.088 → 0.088 | 0.094 → 0.094 | 0.102 → 0.097 | 0.107 → 0.099 |
| Substring | 0.148 → 0.154 | 0.944 → 0.901 | 8.271 → 8.734 | 41.362 → 40.960 |
| Cancel page | 0.098 → 0.106 | 0.113 → 0.113 | 0.120 → 0.135 | 0.171 → 0.180 |
| Revise | 0.716 → 0.719 | 0.845 → 0.773 | 0.897 → 0.955 | 1.209 → 1.086 |
| Delete | 0.604 → 0.623 | 0.652 → 0.638 | 0.752 → 0.686 | 0.700 → 0.688 |
| Restore | 0.601 → 0.636 | 0.601 → 0.593 | 0.617 → 0.622 | 0.642 → 0.633 |
| Start | 1.127 → 1.098 | 1.148 → 1.095 | 1.241 → 1.303 | 1.980 → 1.903 |
| Complete | 1.016 → 1.021 | 0.995 → 1.012 | 1.070 → 1.070 | 1.036 → 1.111 |
| Review | 0.327 → 0.320 | 0.320 → 0.319 | 0.330 → 0.338 | 0.330 → 0.342 |
| Analytics | 0.264 → 0.271 | 0.258 → 0.267 | 0.263 → 0.265 | 0.278 → 0.269 |
| Export | 0.735 → 0.615 | 6.727 → 5.516 | 73.713 → 55.726 | 385.897 → 292.678 |
| Peak RSS in MiB | 22.1 → 22.2 | 24.1 → 22.3 | 63.3 → 38.6 | 229.1 → 111.7 |
| Database bytes | 143,360 → 143,360 | 688,128 → 688,128 | 5,971,968 → 5,971,968 | 29,589,504 → 29,589,504 |

At 50,000 rows, peak process RSS fell by about 51%, import time by 13%
and export time by 24%. The file size did not change. Migration took about
19% longer with pre-upgrade validation enabled. The 25-row filtered page
took 0.414 ms compared with 0.380 ms. Differences of a few hundredths of
a millisecond on this host are too small to establish a general regression
or speedup. Substring latency scales with bank size.

### Earlier methodology

[The ABI workload](tests/workload.py) uses a temporary file per run and
synthetic four-choice records with ten section labels and a 200-byte
explanation. It imports one JSON array, closes the file, reconstructs the
schema 2 layout for this disposable fixture and vacuums it outside the
timed section. Migration is a real hasu_open. Reopen is the next schema 4
open. Separate interoperability testing uses files written by 6ff12c5.

The page request filters section 7 and limits to 25. The two searches use
question.page for the last prompt or its numeric suffix. Cancel page is the
entire call through cancellation after one emitted item. It does not measure
parser or lock wait latency. Revise, delete and restore target row 1. Start
selects 30 questions. Completion, review and learning.analytics cover **one**
completed 30-item submission. These data say little about long histories,
Unicode search, adaptive order or the time to render responses.

Timings include C ABI processing and output allocation. Request generation,
response freeing and client parsing are excluded. Idle RSS is VmRSS after
opening an empty database. Peak is process VmHWM after the whole run. Both
include the interpreter, synthetic input and SQLite. They are not isolated
library heap measurements. Database size is the main file after closing.
Filesystem caching, shared host load and timer noise are uncontrolled.
These are workload observations, not latency or memory guarantees.

### Earlier reproduction

Use separate source directories at d88ea14db58c57c1a82daa4aadc81b6a58b79e07
and the refinement candidate. From the candidate checkout, configure the two
builds with identical flags. Set BASE_SOURCE to the baseline source directory.

```sh
cmake -S "$BASE_SOURCE" -B build-before -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake -S . -B build-after -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build build-before -j2
cmake --build build-after -j2
for trial in 1 2 3; do
    for build in build-before build-after; do
        for size in 100 1000 10000 50000; do
            python3 tests/workload.py "$build/libhasu_kernel.so" "$size"
        done > "$build/trial-$trial.jsonl"
    done
done
```

For each metric take the middle of the three observations at the same size
and build. Divide KiB by 1,024 for MiB. Divide row count by median import
seconds for throughput. Run the Python harness only on Linux with /proc.
Python is a test client and is not required by the library.

## Compact page fixture

Debug shared kernel_integrity serializes both parsed responses with compact
JSON. For 100 fill rows with 8192 metadata bytes each, full browse used
846351 bytes and summaries used 32769 bytes (96.1% smaller). Token length varies.

## Schema 4 next-generation branch

Linux x86-64 AMD EPYC sandbox, four visible CPUs, about 4 GiB RAM,
GCC 14.2 Release shared. Base 174baef and candidate library f87092a.
Run once per size in a new temporary database. Times measure individual
ABI calls in milliseconds unless marked warm (median of five for search).
Peak KiB is Linux process VmHWM including Python and buffers. Phases run
in separate processes. These are observations without confidence bounds.
The grouped early-fill outlier in the baseline and small differences in
unchanged export code warrant repeated measurements before inference.

```sh
python3 tests/mixed.py /path/to/base/libhasu_kernel.so 100000
for n in 0 1 100 1000 10000 50000 100000; do
    HASU_HISTORY=1000 python3 tests/mixed.py build/libhasu_kernel.so "$n"
done
```

| 100k metric | Base | Candidate | Change |
|---|---:|---:|---:|
| import | 3981.513 | 4092.088 | +2.8% |
| start | 3.394 | 3.192 | -6.0% |
| group | 11.732 | 3.792 | -67.7% |
| pageWarm | 0.29 | 0.302 | +4.1% |
| substringWarm | 85.365 | 88.31 | +3.4% |
| export | 680.043 | 717.641 | +5.5% |
| createPeakKiB | 214588 | 214480 | -0.1% |
| groupPeakKiB | 25692 | 25896 | +0.8% |
| exportPeakKiB | 60584 | 60320 | -0.4% |

| rows | compact | detail | maximumPreview | bulk | rowEvidence | hierarchy |
|---:|---:|---:|---:|---:|---:|---:|
| 0 | 0.077 | — | — | — | — | — |
| 1 | 0.111 | 0.076 | 0.096 | 9.412 | 62.347 | 50.475 |
| 100 | 1.061 | 0.08 | 0.525 | 10.094 | 55.26 | 50.8 |
| 1000 | 1.008 | 0.084 | 4.719 | 97.504 | 55.046 | 58.008 |
| 10000 | 1.111 | 0.154 | 53.711 | 95.034 | 56.504 | 143.907 |
| 50000 | 0.985 | 0.151 | 258.917 | 97.082 | 51.674 | 310.125 |
| 100000 | 0.965 | 0.14 | 506.808 | 93.915 | 57.607 | 592.185 |

At 100k, compact responses used 20049 bytes versus 41606 for 100 full
mixed rows. Maximum preview requests 30 items split evenly across an
unrestricted and a section-0 group. The full candidate phase peaked at
46356 KiB. Bulk updates the topic on up to 1000 rows. History adds 1000
single-item sessions repeating row 1 with alternating responses after
four blank submissions and the topic edit. Before the edit and additional
history the hierarchy scan took 525.26 ms. The history process peaked at
27260 KiB. Final database size was 82010112 bytes including the extra
writes. Avoid comparing that size to the unextended baseline. Neither
the history shape nor these cold samples establish general latency bounds.

## Expanded schema 4 workload

Linux x86-64 AMD EPYC sandbox, four visible processors, 4 GiB RAM,
GCC 14.2, Release shared, exact dependency pins. Mixed benchmark base
174baef and 8bc52c8. The latter includes revision capture, expanded
operations and validation. The parser and history optimization below followed
this run. Medians across three fresh processes per metric (warm substring
and page use each process's five-sample median). Individual measurements
vary with filesystem and machine load. Timings are ms and process peaks
are KiB, including Python and request buffers. No p95 from these triples.

| 100000 mixed rows | Base | Expanded | Change |
|---|---:|---:|---:|
| import | 3974.635 | 4004.449 | +0.75% |
| start | 3.273 | 3.077 | -5.99% |
| group | 3.487 | 3.357 | -3.73% |
| pageWarm | 0.29 | 0.301 | +3.79% |
| substringWarm | 85.365 | 85.212 | -0.18% |
| export | 683.636 | 683.635 | -0.00% |
| createPeakKiB | 214540 | 214776 | +0.11% |
| exportPeakKiB | 60552 | 61004 | +0.75% |

### Independent workloads

Run `python3 -B tests/scaling.py build/libhasu_kernel.so` on Linux.
The harness uses a new temporary workspace per workload, child processes
per phase and synthetic records. Timings exclude Python JSON decoding.
At 100000 uniform rows the request was 16336531 bytes. Opening took
3.138 ms, import 3544.696 ms (28211 rows/s), database size 49717248 bytes.
Process RSS samples (KiB) were 24800 immediately after opening, 41324
with the wire request, up to 130296 while parsing or discovering records,
130328 after collection, up to 130520 while projecting and inserting, and
130524 after serialization. ABI callbacks cannot separate parsing from
discovery or insertion from projection. VmHWM includes the Python harness
and allocator retention. None of these numbers isolate Kernel allocations.

| Uniform query | Samples | Median ms | p95 ms | Max ms | Output bytes |
|---|---:|---:|---:|---:|---:|
| question.summaries | 40 | 0.85 | 0.964 | 1.015 | 21711 |
| question.detail | 40 | 0.029 | 0.048 | 0.058 | 202 |
| question.query | 1 | 268.518 | — | 268.518 | 129 |
| question.facets | 1 | 665.908 | — | 665.908 | 943 |
| exam.start | 40 | 2.12 | 2.3 | 3.492 | 5128 |
| exam.draw | 1 | 7.511 | — | 7.511 | 5232 |
| exam.maximum | 1 | 584.337 | — | 584.337 | 5128 |
| exam.complete | 1 | 1.262 | — | 1.262 | 707 |
| exam.review | 1 | 1.165 | — | 1.165 | 6308 |
| review.workload | 1 | 4.411 | — | 4.411 | 38 |

Reopen took 0.529 ms. The query case scans all scopes for a
missing literal. Facets include eligibility. Eight overlapping groups each
match every row. Query process peak reached 110544 KiB. Cancellation
at callback 5 during a no-match scan took 0.072 ms
from the request to return in one observation. It is not a latency bound.

| Workload | Rows | Operation | ms | Phase peak KiB |
|---|---:|---|---:|---:|
| audit | 100000 | workspace.health | 1922.062 | 36968 |
| backup | 100000 | workspace.backup | 895.443 | 26632 |
| duplicates | 100000 | question.duplicates | 584.217 | 35040 |
| duplicates | 100000 | learning.equivalence | 1053.365 | 35040 |
| sparse | 100000 | exam.maximumPreview | 474.475 | 47436 |
| unicode | 10000 | unicodeMatch | 1.322 | 25948 |
| unicode | 10000 | question.query | 15.863 | 25948 |
| long | 1000 | question.browse | 10.588 | 26956 |
| long | 1000 | question.summaries | 1.247 | 26956 |
| unresolved | 10000 | question.summaries | 4.896 | 25436 |
| unresolved | 10000 | exam.start | 2.585 | 25436 |
| revisions | 1000 | question.revisions | 4.07 | 25412 |

The duplicate bank has 128 exact groups. The sparse bank has one rare
section member per thousand. Unicode searches include a folded match
and a no-match scan. The long bank adds a 300-line explanation per row.
The unresolved bank has one keyed row in ten. Revisions reads a history
after 1000 edits. Additional scenarios use tests/mixed.py at 0, 1, 100,
1000, 10000, 50000 and 100000 rows as above.

| Rows | Sessions | Width | Repeat pool | Move every | Hide every | Evidence | Hierarchy | Recommend | Plan | Adaptive |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1000 | 100 | 1 | 1 | 0 | 0 | 1.747 | 7.066 | 6.488 | 6.453 | 7.972 |
| 10000 | 1000 | 1 | 1 | 0 | 0 | 16.59 | 63.526 | 62.219 | 63.069 | 83.84 |
| 10000 | 1000 | 30 | 300 | 100 | 10 | 217.541 | 257.196 | 248.553 | 243.717 | 271.807 |
| 10000 | 1000 | 30 | 10000 | 0 | 0 | 220.012 | 272.205 | 261.753 | 263.514 | 289.777 |

All history cells are single observations in ms. A move changes row 1's
topic periodically during submission. Hiding affects every nth row after
submission. Zero disables that mutation. These are workload costs, not
claims about arbitrary hardware. No evidence cache was introduced.

### Completion-order validation

Run `python3 -B tests/history_scan.py before.so candidate.so` with Release
shared builds of 8bc52c8 and 2e82499. The script duplicates one synthetic
submitted snapshot in a disposable database to isolate scan costs. There
are 3000 sessions of 30 rows each. It checks all 90000 grades and 30
distinct graded rows. Five measured calls per build follow one warm-up.

SQLite EXPLAIN QUERY PLAN changed from a session_chronology scan with
a temporary B-tree sort to a session_completion_order range search.
SQL alone went from 33.699 to 13.127 ms median. An earlier index-only
experiment failed to improve the complete operation (533.756 to 553.825
ms). With reduced copies and JSON key allocations the full validated
call measured 535.636 to 513.111 ms, a 4.2% reduction in that run.
Parsing still dominates. Timings include the harness and local I/O.

### Final runtime check

Run `python3 -B tests/mixed.py build/libhasu_kernel.so 100000` three
times for each revision. The baseline is the same three observations as
the expanded workload above. Candidate measurements were taken after
sanitizer jobs exited. These runs were separated in time. Small changes
can reflect host variation. Times are medians in ms and memory is process
peak KiB, including the harness.

| Mixed metric | 174baef | 2e82499 | Change |
|---|---:|---:|---:|
| import | 3974.635 | 4041.895 | +1.69% |
| start | 3.273 | 3.382 | +3.33% |
| group | 3.487 | 3.686 | +5.71% |
| pageWarm | 0.29 | 0.295 | +1.72% |
| substringWarm | 85.365 | 90.115 | +5.56% |
| export | 683.636 | 682.923 | -0.10% |
| createPeakKiB | 214540 | 214656 | +0.05% |
| exportPeakKiB | 60552 | 60668 | +0.19% |

Run `python3 -B tests/migration_cost.py candidate.so schema1.so schema2.so schema3.so`
using the historical libraries in VERIFICATION.md. For 10000 synthetic
rows the respective single migration opens took 76.915, 76.759 and
42.922 ms. Each migrated export matched its legacy source.
