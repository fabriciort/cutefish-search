cmake_minimum_required(VERSION 3.20)
project(cutefish_spotlight LANGUAGES CXX)

find_package(CutefishToolkit CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_package(LibLZMA REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SQLite3 REQUIRED IMPORTED_TARGET sqlite3)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The C++ core that replaced the Python package: parser, indexer, engine, IPC.
add_library(spotlight_core STATIC
    src/spotlight/actions.cpp
    src/spotlight/apps.cpp
    src/spotlight/calculator.cpp
    src/spotlight/clipboard_store.cpp
    src/spotlight/config.cpp
    src/spotlight/controller.cpp
    src/spotlight/daemon.cpp
    src/spotlight/desktop.cpp
    src/spotlight/dictionary.cpp
    src/spotlight/engine.cpp
    src/spotlight/indexer.cpp
    src/spotlight/ipc.cpp
    src/spotlight/json_util.cpp
    src/spotlight/mime.cpp
    src/spotlight/platform.cpp
    src/spotlight/plist.cpp
    src/spotlight/sha256.cpp
    src/spotlight/shortcuts.cpp
    src/spotlight/sqlite.cpp
    src/spotlight/text.cpp
    src/spotlight/url.cpp
    src/spotlight/xml.cpp
)
target_include_directories(spotlight_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/spotlight
)
target_compile_options(spotlight_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(spotlight_core PUBLIC
    Cutefish::Toolkit
    PkgConfig::SQLite3
    Threads::Threads
)

# Public commands. The overlay stays a separate ELF, as before.
add_executable(cutefish-spotlight src/spotlight/main_spotlight.cpp)
target_link_libraries(cutefish-spotlight PRIVATE spotlight_core)

add_executable(cutefish-spotlightd src/spotlight/main_spotlightd.cpp)
target_link_libraries(cutefish-spotlightd PRIVATE spotlight_core)

add_executable(overlay src/overlay.cpp src/golden_gate.cpp)
target_compile_features(overlay PRIVATE cxx_std_20)
target_link_libraries(overlay PRIVATE Cutefish::Toolkit)

# Debian packager, the C++ replacement for build_deb.py.
add_executable(build_deb tools/build_deb.cpp)
target_compile_options(build_deb PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(build_deb PRIVATE LibLZMA::LibLZMA)

# Side-by-side visual comparator for Golden Gate offscreen PNG renders.
add_executable(compare_golden_gate tools/compare_golden_gate.cpp)
target_compile_features(compare_golden_gate PRIVATE cxx_std_20)
target_compile_options(compare_golden_gate PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(compare_golden_gate PRIVATE Cutefish::Toolkit)

enable_testing()
foreach(test_name spotlight native golden_gate)
    add_executable(test_${test_name} tests/test_${test_name}.cpp)
    target_include_directories(test_${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_compile_options(test_${test_name} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_link_libraries(test_${test_name} PRIVATE spotlight_core)
    add_test(NAME ${test_name} COMMAND test_${test_name})
endforeach()
set_tests_properties(native PROPERTIES
    ENVIRONMENT "SPOTLIGHT_OVERLAY=$<TARGET_FILE:overlay>"
    TIMEOUT 180)
set_tests_properties(golden_gate PROPERTIES
    ENVIRONMENT "SPOTLIGHT_OVERLAY=$<TARGET_FILE:overlay>"
    TIMEOUT 180)
set_tests_properties(spotlight PROPERTIES TIMEOUT 180)
