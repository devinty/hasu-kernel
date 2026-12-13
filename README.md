# Hasu Kernel

Hasu Kernel is a headless C++20 library for user-owned question banks and examinations. Workspaces start empty. See [API](API.md) and [architecture](ARCHITECTURE.md).

    cmake -S . -B build -G Ninja
    cmake --build build
    ctest --test-dir build --output-on-failure

Use a separate build directory and -DBUILD_SHARED_LIBS=ON for the shared library. Dependencies are SQLite 3.46.1, nlohmann/json 3.11.3 and ICU 76.1. The CMake target is Hasu::Kernel. Native consumers can also compile against include/hasu_kernel.h and link directly.

MIT licensed. Marking, blueprint rounding, import and scheduling adapt algorithms from fancy.ai under MIT. No bundled bank or assets were transferred.

To install the build, run cmake --install build --prefix /your/prefix. The package exports Hasu::Kernel through find_package(HasuKernel 0.1 CONFIG REQUIRED). The tests/consumer project builds as C only and can use either a static or shared install. Use distinct prefixes for the two variants. Set CMAKE_PREFIX_PATH to the chosen install prefix.
