cmake_minimum_required(VERSION 3.22.1)
project(pw_psprecomp_tools LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(PW_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(PSPRECOMP_DIR "${PW_REPO_ROOT}/native/psprecomp")
set(PW_DEFAULT_NIDS_CSV "${PW_REPO_ROOT}/configs/nids.csv")

add_library(psprecomp_host STATIC
    "${PSPRECOMP_DIR}/src/decoder.cpp"
    "${PSPRECOMP_DIR}/src/deflate.cpp"
    "${PSPRECOMP_DIR}/src/elf32.cpp"
    "${PSPRECOMP_DIR}/src/guest_memory.cpp"
    "${PSPRECOMP_DIR}/src/interpreter.cpp"
    "${PSPRECOMP_DIR}/src/nid_registry.cpp"
    "${PSPRECOMP_DIR}/src/program_analysis.cpp"
    "${PSPRECOMP_DIR}/src/runtime.cpp"
    "${PSPRECOMP_DIR}/src/sha256.cpp"
)

target_include_directories(psprecomp_host PUBLIC
    "${PSPRECOMP_DIR}/include"
)

target_compile_options(psprecomp_host PRIVATE
    -Wall
    -Wextra
    -Wno-unused-parameter
)

add_executable(psp_analyze
    analyzer_main.cpp
)
target_link_libraries(psp_analyze PRIVATE psprecomp_host)
target_compile_definitions(psp_analyze PRIVATE
    PSPRECOMP_DEFAULT_NIDS_CSV="${PW_DEFAULT_NIDS_CSV}"
)
target_compile_options(psp_analyze PRIVATE -Wall -Wextra -Wno-unused-parameter)

add_executable(psp_recomp
    codegen_main.cpp
)
target_link_libraries(psp_recomp PRIVATE psprecomp_host)
target_compile_options(psp_recomp PRIVATE -Wall -Wextra -Wno-unused-parameter)

add_executable(psp_dump_function
    dump_function.cpp
)
target_link_libraries(psp_dump_function PRIVATE psprecomp_host)
target_compile_options(psp_dump_function PRIVATE -Wall -Wextra -Wno-unused-parameter)
