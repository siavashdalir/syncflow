cmake_minimum_required(VERSION 3.20)
project(SyncFlow VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(SYNCFLOW_BUILD_TESTS "Build SyncFlow core tests" ON)
set(XLIVE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/xlive" CACHE PATH "Path to the Xlive UI framework checkout")
if(NOT EXISTS "${XLIVE_DIR}/ui.hpp" OR NOT EXISTS "${XLIVE_DIR}/framework.hpp")
    message(FATAL_ERROR "Xlive UI framework is missing. Run: git submodule update --init --recursive")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)
pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
pkg_check_modules(PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)
pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c)
find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)

add_library(syncflow_core
    src/core/file_service.cpp
    src/core/chat_store.cpp
    src/core/llm_client.cpp
    src/core/command_policy.cpp
    src/core/sandbox.cpp
    src/editor/scanner.cpp
    src/editor/editor_document.cpp
)
target_include_directories(syncflow_core PUBLIC include)
target_link_libraries(syncflow_core PUBLIC
    SQLite::SQLite3
    PkgConfig::CURL
    PkgConfig::JSONC
    Threads::Threads
)
target_compile_options(syncflow_core PRIVATE -Wall -Wextra -Wpedantic)

add_executable(syncflow
    src/main.cpp
    src/ui/main_window.cpp
)
target_include_directories(syncflow PRIVATE include "${XLIVE_DIR}")
target_link_libraries(syncflow PRIVATE
    syncflow_core
    PkgConfig::X11
    PkgConfig::CAIRO
    PkgConfig::PANGOCAIRO
)
target_compile_options(syncflow PRIVATE -Wall -Wextra -Wpedantic)

if(SYNCFLOW_BUILD_TESTS)
    enable_testing()
    add_executable(syncflow_tests tests/test_core.cpp)
    target_link_libraries(syncflow_tests PRIVATE syncflow_core)
    target_compile_options(syncflow_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME syncflow_core COMMAND syncflow_tests)
endif()

install(TARGETS syncflow RUNTIME DESTINATION bin)
