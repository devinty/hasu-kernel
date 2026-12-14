# Phase 1 storage measurements

One local Release run per size, GCC 14.2, SQLite 3.46.1, static library, fresh file per run. Times are milliseconds measured with steady_clock around successful hasu_call invocations without progress callbacks. Generation, workspace open, response freeing and file removal are outside the timers. Each run imports an array of generated four-choice records, reads up to 100 rows for Section 2, searches for the prefix `Benchmark record 999`, starts a 30-item session, then exports the complete bank. The search matches different numbers of records at different sizes. Database bytes are measured after close.

| Questions | Input bytes | Database bytes | Import | Filtered page | Search | Exam start | Export |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1,000 | 358781 | 765952 | 20.37 | 0.75 | 0.08 | 1.09 | 0.58 |
| 10,000 | 3607781 | 6860800 | 205.85 | 1.01 | 0.18 | 1.13 | 6.84 |
| 50,000 | 18127781 | 34111488 | 1046.26 | 1.05 | 0.18 | 1.13 | 26.63 |
| 100,000 | 36277781 | 68337664 | 2113.29 | 1.02 | 0.81 | 1.26 | 56.23 |

Run from the repository root with a fresh database path. The executable refuses existing files and removes its own database after success. CSV column order follows the table.

```sh
cmake -S . -B build/measure -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF
cmake --build build/measure --target kernel_benchmark
for count in 1000 10000 50000 100000; do
    build/measure/kernel_benchmark "$count" build/measure/bench.db || exit 1
done
```

These single samples do not establish latency percentiles, peak memory, long-history costs or performance on user workspaces.
