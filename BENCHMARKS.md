# Linux workflow measurements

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

## What was measured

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

## Reproduction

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
