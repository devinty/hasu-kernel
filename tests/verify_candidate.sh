#!/bin/sh
# Linux, from repository root. Provide schema 1, 2, 3 and Desktop schema 4
# shared libraries (absolute paths). Build dependencies must be preinstalled.
set -eu
if [ "$#" -ne 4 ]; then
    echo "usage: sh tests/verify_candidate.sh schema1.so schema2.so schema3.so desktop.so" >&2
    exit 2
fi
for library in "$@"; do test -f "$library"; done
root=$(mktemp -d)
echo "Retaining build and verification artifacts in $root"
export CMAKE_BUILD_PARALLEL_LEVEL=${CMAKE_BUILD_PARALLEL_LEVEL:-2}
for config in Release Debug; do
    for shared in ON OFF; do
        d="$root/$config-$shared"
        cmake -G Ninja -S . -B "$d" -DCMAKE_BUILD_TYPE="$config" -DBUILD_SHARED_LIBS="$shared" \
            '-DCMAKE_C_FLAGS=-Wall -Wextra -Wpedantic' '-DCMAKE_CXX_FLAGS=-Wall -Wextra -Wpedantic'
        cmake -Dbuild="$d" -Dconfig="$config" -P tests/portable.cmake
        if [ "$shared" = ON ]; then
            for test in examples advanced races oracles; do
                python3 -B "tests/$test.py" "$d/libhasu_kernel.so"
            done
        fi
    done
done
lib="$root/Release-ON/libhasu_kernel.so"
"$root/Release-ON/kernel_hardening" --stress
python3 -B tests/evolution_model.py
python3 -B tests/interop.py "$@" "$lib"
python3 -B tests/update.py "$lib" "$@"
python3 -B tests/recovery.py "$lib" "$1" "$2" "$3"
cmake -G Ninja -S tests/embedded -B "$root/embedded" -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Debug
cmake --build "$root/embedded"
ctest --test-dir "$root/embedded" --output-on-failure
cmake -G Ninja -S . -B "$root/only" -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON
cmake --build "$root/only"
nm -D --defined-only "$root/only/libhasu_kernel.so" | grep ' T hasu_'
ldd "$root/only/libhasu_kernel.so"
for kind in address,undefined,float-cast-overflow thread; do
    d="$root/$kind"
    flags="-fsanitize=$kind -fno-omit-frame-pointer -g1"
    cmake -G Ninja -S . -B "$d" -DCMAKE_BUILD_TYPE=Debug -DBUILD_SHARED_LIBS=OFF \
        "-DCMAKE_C_FLAGS=$flags" "-DCMAKE_CXX_FLAGS=$flags" -DCMAKE_EXE_LINKER_FLAGS=-no-pie
    cmake --build "$d"
    ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir "$d" --output-on-failure
    if [ "$kind" != thread ]; then
        for test in requests storage; do
            g++ -std=c++20 -Wall -Wextra -Wpedantic -Iinclude "-fsanitize=$kind" \
                -fno-omit-frame-pointer -no-pie "tests/mutate_$test.cpp" \
                "$d/libhasu_kernel.a" -lsqlite3 -licuuc -o "$d/$test"
            ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 "$d/$test"
        done
    fi
done
