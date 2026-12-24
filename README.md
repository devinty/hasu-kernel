# Hasu Kernel

Hasu Kernel is a headless C++20 library for user-owned question banks and examinations. Workspaces start empty. See [API](API.md) and [architecture](ARCHITECTURE.md).

Start with `kernel.capabilities` on an open handle. The development branch
adds guarded batch edits, exact quota feasibility, practice planning and
learning evidence. [Replayable examples](examples.jsonl) cover every
operation. See the [consumer walkthrough](REFINEMENT.md#consumer-adoption)
and [verification status](NEXT.md) before adopting a new dependency pin.

    cmake -S . -B build -G Ninja
    cmake --build build
    ctest --test-dir build --output-on-failure

Use a separate build directory and -DBUILD_SHARED_LIBS=ON for the shared library. Dependencies are SQLite 3.46.1, nlohmann/json 3.11.3 and ICU 76.1. The CMake target is Hasu::Kernel. Native consumers can also compile against include/hasu_kernel.h and link directly.

MIT licensed. Marking, blueprint rounding, import and scheduling adapt algorithms from fancy.ai under MIT. No bundled bank or assets were transferred.

To install the build, run cmake --install build --prefix /your/prefix. The package exports Hasu::Kernel through find_package(HasuKernel 0.1 CONFIG REQUIRED). The tests/consumer project builds as C only and can use either a static or shared install. Use distinct prefixes for the two variants. Set CMAKE_PREFIX_PATH to the chosen install prefix.

## Independent C consumer

Use `#include <hasu_kernel.h>`, check ABI 1, open a workspace, call
operations with UTF-8 JSON and free both outputs with hasu_free. Serialize
calls on each handle and join workers before close. The [standalone C
consumer](tests/consumer/main.c) covers import, paging, selection, submission,
review, export and cleanup using only the installed header and library.
See [API](API.md) for data guarantees and [verification](VERIFICATION.md)
for the tested configurations. No presentation framework is required.

## Release validation

Use CMake 3.24 or newer and a C++20 toolchain. CI uses Debian trixie
with build-essential, cmake, ninja-build, libsqlite3-dev, nlohmann-json3-dev
and libicu-dev. Configuration requires the exact dependency versions above.

    cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
    cmake --build build-release
    ctest --test-dir build-release --output-on-failure
    cmake --install build-release --prefix "$PWD/build-release/stage"
    cmake -S tests/consumer -B build-release/consumer -G Ninja -DCMAKE_PREFIX_PATH="$PWD/build-release/stage"
    cmake --build build-release/consumer
    ctest --test-dir build-release/consumer --output-on-failure

Repeat in fresh directories for Debug and static builds. Use
`-DBUILD_TESTING=OFF` for a library-only build. The installed C header is
`hasu_kernel.h`. Static consumers need the build dependencies and C++ runtime.
Shared consumers need compatible runtime libraries.

The current integration candidate retains the alpha version string, ABI 1
and upgrades workspaces to schema 4. Back up before opening. Pin a verified Git commit for integration. See the
[changelog](CHANGELOG.md) for validation changes and release gates.

## Automatic update integration

Before opening a user file, open `:memory:` and call `workspace.preflight`.
Use the [Desktop decision table](COMPATIBILITY.md), [backup and recovery
sequence](BACKUP.md) and [migration report](MIGRATION.md). See
[verification and benchmark results](VERIFICATION.md). Kernel owns SQLite
and remains independent of application installation and networking.

## Engine refinement candidate

Desktop can continue using d88ea14. See the [separate API guide](REFINEMENT.md)
for preflight, backup, restore and the optional workflows. Review the
[handoff](ROADMAP.md) before changing a dependency pin. [Benchmark results](BENCHMARKS.md)
include reproducible Linux commands and resource limitations.

## Import regression tests

The hardening test exercises JSON arrays, nested collections, JSON Lines
and CSV against temporary SQLite workspaces. It also covers representative
legacy aliases and a fancy.ai schema 1 profile. Run the larger version
with `./build-release/kernel_hardening --stress` after building tests.
It checks 10,000 records per format, cancellation at the final row,
export and reimport, scoring, analytics, reopening and SQLite integrity.

See [verification results](VERIFICATION.md) for migration, cross-binary and sanitizer checks.

## Next-generation development branch

Start with [feature negotiation](API.md#feature-negotiation) on an empty
handle. ABI 1 and schema 4 remain unchanged. See the [consumer workflow](REFINEMENT.md#optional-schema-4-workflow)
and [development checkpoint](NEXT.md) for tested scope and remaining gates.
