cmake_minimum_required(VERSION 3.10)
project(SimpleDB CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)
find_package(FLEX REQUIRED)
find_package(BISON REQUIRED)

# Generate Bison parser first (Flex needs sql.tab.hh for token definitions).
set(PARSER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/parser)
set(GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/parser_gen)
file(MAKE_DIRECTORY ${GEN_DIR})

# Bison generates sql.tab.cc and sql.tab.hh
BISON_TARGET(SQLParser ${PARSER_DIR}/sql.y ${GEN_DIR}/sql.tab.cc
    DEFINES_FILE ${GEN_DIR}/sql.tab.hh
    COMPILE_FLAGS "-d")

# Flex generates lex.yy.c (C code, compiled as C++)
FLEX_TARGET(SQLLexer ${PARSER_DIR}/sql.l ${GEN_DIR}/lex.yy.cc)

# Add the generated directory to the include path so Flex can find sql.tab.hh.
ADD_FLEX_BISON_DEPENDENCY(SQLLexer SQLParser)

# Core engine sources (no networking) shared by the server and the tests.
set(ENGINE_SOURCES
    src/common/value.cpp
    src/common/schema.cpp
    src/storage/page.cpp
    src/storage/pager.cpp
    src/storage/heap_file.cpp
    src/storage/catalog.cpp
    src/storage/database.cpp
    src/parser/fb_parser.cpp
    src/execution/expr_eval.cpp
    src/execution/executor.cpp
    src/index/index_manager.cpp
    src/concurrency/lock_manager.cpp
    src/concurrency/redo_log.cpp
    src/concurrency/transaction_manager.cpp
)

# The generated sources from Flex and Bison.
set(GENERATED_SOURCES
    ${BISON_SQLParser_OUTPUTS}
    ${FLEX_SQLLexer_OUTPUTS}
)

# Server executable (includes the POSIX socket networking layer).
add_executable(simpledb
    src/main.cpp
    src/network/server.cpp
    ${ENGINE_SOURCES}
    ${GENERATED_SOURCES}
)
target_include_directories(simpledb PRIVATE src ${GEN_DIR})
target_link_libraries(simpledb PRIVATE Threads::Threads)

# Unit tests: link only the engine (no networking) so they build and run on any
# platform, including Windows/MinGW.
enable_testing()

# Common function to set up test targets.
function(add_test_target name test_source)
    add_executable(${name}
        ${test_source}
        ${ENGINE_SOURCES}
        ${GENERATED_SOURCES}
    )
    target_include_directories(${name} PRIVATE src ${GEN_DIR})
    target_link_libraries(${name} PRIVATE Threads::Threads)
endfunction()

add_test_target(simpledb_tests src/tests/test_phase0.cpp)
add_test(NAME phase0 COMMAND simpledb_tests)

add_test_target(simpledb_tests_phase1 src/tests/test_phase1.cpp)
add_test(NAME phase1 COMMAND simpledb_tests_phase1)

add_test_target(simpledb_tests_phase2 src/tests/test_phase2.cpp)
add_test(NAME phase2 COMMAND simpledb_tests_phase2)
