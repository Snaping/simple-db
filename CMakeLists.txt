cmake_minimum_required(VERSION 3.10)
project(SimpleDB CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

# Core engine sources (no networking) shared by the server and the tests.
set(ENGINE_SOURCES
    src/common/value.cpp
    src/common/schema.cpp
    src/storage/page.cpp
    src/storage/pager.cpp
    src/storage/heap_file.cpp
    src/storage/catalog.cpp
    src/storage/database.cpp
    src/parser/lexer.cpp
    src/parser/parser.cpp
    src/execution/expr_eval.cpp
    src/execution/executor.cpp
    src/index/index_manager.cpp
)

# Server executable (includes the POSIX socket networking layer).
add_executable(simpledb
    src/main.cpp
    src/network/server.cpp
    ${ENGINE_SOURCES}
)
target_include_directories(simpledb PRIVATE src)
target_link_libraries(simpledb PRIVATE Threads::Threads)

# Unit tests: link only the engine (no networking) so they build and run on any
# platform, including Windows/MinGW.
enable_testing()
add_executable(simpledb_tests
    src/tests/test_phase0.cpp
    ${ENGINE_SOURCES}
)
target_include_directories(simpledb_tests PRIVATE src)
target_link_libraries(simpledb_tests PRIVATE Threads::Threads)
add_test(NAME phase0 COMMAND simpledb_tests)

# Phase 1 tests: real parser (lexer/AST/recursive descent), complex WHERE,
# INNER JOIN, and aggregates (COUNT/SUM/AVG, GROUP BY).
add_executable(simpledb_tests_phase1
    src/tests/test_phase1.cpp
    ${ENGINE_SOURCES}
)
target_include_directories(simpledb_tests_phase1 PRIVATE src)
target_link_libraries(simpledb_tests_phase1 PRIVATE Threads::Threads)
add_test(NAME phase1 COMMAND simpledb_tests_phase1)

# Phase 2 tests: B+ tree, IndexManager, and the index-aware optimizer.
add_executable(simpledb_tests_phase2
    src/tests/test_phase2.cpp
    ${ENGINE_SOURCES}
)
target_include_directories(simpledb_tests_phase2 PRIVATE src)
target_link_libraries(simpledb_tests_phase2 PRIVATE Threads::Threads)
add_test(NAME phase2 COMMAND simpledb_tests_phase2)
