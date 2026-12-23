cmake_minimum_required(VERSION 3.24)
project(EmbeddedKernel LANGUAGES C CXX)
add_subdirectory(../.. kernel)
add_executable(embedded_consumer ../consumer/main.c)
target_link_libraries(embedded_consumer PRIVATE Hasu::Kernel)
enable_testing()
add_test(NAME embedded_workflow COMMAND "${CMAKE_COMMAND}"
    "-Dprogram=$<TARGET_FILE:embedded_consumer>" -P "${CMAKE_CURRENT_SOURCE_DIR}/../consumer/run.cmake")
