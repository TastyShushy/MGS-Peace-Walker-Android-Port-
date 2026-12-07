cmake_minimum_required(VERSION 3.22.1)
project(pw_native LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Verbatim upstream pspdecrypt PRX decryption + KIRK/AES/SHA-1 dependencies
# (excludes PSAR, IPL, and CLI modules).
add_library(pw_prxdecrypt STATIC
    third_party/pspdecrypt/PrxDecrypter.cpp
    third_party/pspdecrypt/libkirk/kirk_engine.c
    third_party/pspdecrypt/libkirk/AES.c
    third_party/pspdecrypt/libkirk/SHA1.c
    third_party/pspdecrypt/libkirk/bn.c
    third_party/pspdecrypt/libkirk/ec.c
)

target_include_directories(pw_prxdecrypt PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/pspdecrypt
)

target_compile_options(pw_prxdecrypt PRIVATE
    -w
)

# Platform-independent core library (compiles on Android NDK and host Linux/macOS/Windows)
add_library(pw_core STATIC
    core/engine_types.cpp
    graphics/dynamic_resolution/resolution_scaler.cpp
    graphics/ge/frame_interpolation.cpp
    graphics/ge/frame_pacing.cpp
    graphics/ge/ge_pipeline_state.cpp
    graphics/ge/ge_software_rasterizer.cpp
    graphics/ge/ge_state.cpp
    graphics/ge/mmpx.cpp
    graphics/ge/texture_decode.cpp
    psp_runtime/psp_memory_map.cpp
    psp_runtime/psp_runtime_interface.cpp
    psp_runtime/psp_cpu_ops.cpp
    psp_runtime/psp_memory_bus.cpp
    psp_runtime/psp_partition_allocator.cpp
    psp_runtime/psprecomp_bridge.cpp
    psp_runtime/audio/atrac_decoder.cpp
    psp_runtime/audio/audio_sink.cpp
    psp_runtime/audio/guest_pcm.cpp
    psp_runtime/audio/sas_core.cpp
    psp_runtime/hle/hle_atrac.cpp
    psp_runtime/hle/hle_common.cpp
    psp_runtime/hle/hle_font.cpp
    psp_runtime/hle/hle_io.cpp
    psp_runtime/hle/hle_media.cpp
    psp_runtime/hle/hle_mpeg.cpp
    psp_runtime/hle/hle_savedata.cpp
    psp_runtime/hle/hle_sysmem_kernel.cpp
    psp_runtime/hle/hle_system_sync.cpp
    psp_runtime/hle/hle_threadman.cpp
    psp_runtime/hle/hle_utility.cpp
    psp_runtime/kernel/eboot_decryptor.cpp
    psp_runtime/kernel/eboot_header_diagnostics.cpp
    psp_runtime/kernel/iso_image.cpp
    psp_runtime/kernel/kernel.cpp
    psp_runtime/movie/avc_decoder.cpp
    psp_runtime/movie/psmf_demuxer.cpp
    psp_runtime/save_data/aes128.cpp
    psp_runtime/save_data/param_sfo.cpp
    psp_runtime/save_data/savedata_crypto.cpp
    psp_runtime/save_data/savedata_store.cpp
    psprecomp/src/decoder.cpp
    psprecomp/src/deflate.cpp
    psprecomp/src/elf32.cpp
    psprecomp/src/guest_memory.cpp
    psprecomp/src/interpreter.cpp
    psprecomp/src/nid_registry.cpp
    psprecomp/src/program_analysis.cpp
    psprecomp/src/runtime.cpp
    psprecomp/src/sha256.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../game/peace_walker/peace_walker_profile.cpp
)

target_include_directories(pw_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..
    ${CMAKE_CURRENT_SOURCE_DIR}/psprecomp/include
)

target_link_libraries(pw_core PUBLIC
    pw_prxdecrypt
)

target_compile_options(pw_core PRIVATE
    -Wall
    -Wextra
    -Wno-unused-parameter
)

set(PW_GENERATED_CORPUS_DIR "" CACHE PATH "Optional directory containing user-generated ULUS-10509 psp_recomp C++ units")
if(PW_GENERATED_CORPUS_DIR AND EXISTS "${PW_GENERATED_CORPUS_DIR}/generated_registry.cpp")
    file(GLOB PW_GENERATED_SOURCES CONFIGURE_DEPENDS
        "${PW_GENERATED_CORPUS_DIR}/generated_unit_*.cpp"
        "${PW_GENERATED_CORPUS_DIR}/generated_registry.cpp"
    )
else()
    set(PW_GENERATED_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../game/peace_walker/generated_stub.cpp")
endif()

if(ANDROID)
    # Android NDK shared runtime library (ARM64 primary, ARMv7 optional)
    add_library(pw_native SHARED
        core/native_engine.cpp
        core/pw_runtime_session.cpp
        graphics/vulkan/descriptor_pools.cpp
        graphics/vulkan/vulkan_backend.cpp
        graphics/opengles/gles_backend.cpp
        jni/pw_jni_bridge.cpp
        platform/android_audio.cpp
        platform/android_display.cpp
        platform/android_performance.cpp
        ${PW_GENERATED_SOURCES}
    )

    target_include_directories(pw_native PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
    )

    target_compile_definitions(pw_native PRIVATE
        VK_USE_PLATFORM_ANDROID_KHR=1
        PW_ANDROID_BUILD=1
    )

    target_compile_options(pw_native PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
        -fvisibility=hidden
    )

    find_library(log-lib log)
    find_library(android-lib android)
    find_library(egl-lib EGL)
    find_library(glesv2-lib GLESv2)

    # Note: libvulkan.so is intentionally loaded dynamically via dlopen() at runtime
    # so the APK never fails to load on OpenGL ES-only devices lacking a Vulkan ICD.
    target_link_libraries(pw_native PRIVATE
        pw_core
        ${android-lib}
        ${log-lib}
        ${egl-lib}
        ${glesv2-lib}
        dl
        m
    )
else()
    # Host C++20 unit test build (used in CI and local developer verification; never linked into APK)
    enable_testing()
    add_executable(pw_core_tests
        tests/test_core.cpp
    )
    target_link_libraries(pw_core_tests PRIVATE pw_core)
    target_compile_options(pw_core_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
    add_test(NAME pw_core_unit_tests COMMAND pw_core_tests)

    add_executable(pw_psp_memory_tests
        tests/test_psp_memory.cpp
    )
    target_link_libraries(pw_psp_memory_tests PRIVATE pw_core)
    target_compile_options(pw_psp_memory_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
    add_test(NAME pw_psp_memory_unit_tests COMMAND pw_psp_memory_tests)

    add_executable(pw_psp_ge_tests
        tests/test_psp_ge.cpp
    )
    target_link_libraries(pw_psp_ge_tests PRIVATE pw_core)
    target_compile_options(pw_psp_ge_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
    add_test(NAME pw_psp_ge_unit_tests COMMAND pw_psp_ge_tests)

    add_executable(pw_psp_hle_tests
        tests/test_psp_hle.cpp
    )
    target_link_libraries(pw_psp_hle_tests PRIVATE pw_core)
    target_compile_options(pw_psp_hle_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
    add_test(NAME pw_psp_hle_unit_tests COMMAND pw_psp_hle_tests)

    find_package(Threads REQUIRED)
    add_executable(pw_psp_kernel_tests
        tests/test_psp_kernel.cpp
    )
    target_link_libraries(pw_psp_kernel_tests PRIVATE pw_core Threads::Threads)
    target_compile_options(pw_psp_kernel_tests PRIVATE -Wall -Wextra -Wno-unused-parameter)
    add_test(NAME pw_psp_kernel_unit_tests COMMAND pw_psp_kernel_tests)
endif()
