cmake_minimum_required(VERSION 3.22.1)
project(pw_psp_analyzer LANGUAGES CXX)

if(ANDROID)
    message(FATAL_ERROR "pw_psp_analyzer is a host-only analysis toolchain and must never be linked into the Android APK.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PW_ENABLE_ANALYZER_TESTS "Build host synthetic ELF/MIPS unit tests" ON)

add_library(pw_psp_analyzer_lib STATIC
    src/elf_loader.cpp
    src/allegrex_decoder.cpp
    src/analyzer.cpp
)

target_include_directories(pw_psp_analyzer_lib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_options(pw_psp_analyzer_lib PRIVATE
    -Wall
    -Wextra
    -Wno-unused-parameter
)

add_executable(pw_psp_analyzer
    src/main.cpp
)

target_link_libraries(pw_psp_analyzer PRIVATE
    pw_psp_analyzer_lib
)

target_compile_options(pw_psp_analyzer PRIVATE
    -Wall
    -Wextra
    -Wno-unused-parameter
)

if(PW_ENABLE_ANALYZER_TESTS)
    enable_testing()
    add_executable(pw_psp_analyzer_tests
        tests/test_psp_analyzer.cpp
    )
    target_link_libraries(pw_psp_analyzer_tests PRIVATE
        pw_psp_analyzer_lib
    )
    add_test(NAME pw_psp_analyzer_unit_tests COMMAND pw_psp_analyzer_tests)
endif()
