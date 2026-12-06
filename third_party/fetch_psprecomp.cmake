# Reproducible pinned source integration for sp00nznet/psprecomp (MIT License)
# Never tracks an unpinned moving branch; always pins exact commit SHA.

set(PW_PSPRECOMP_REPO "https://github.com/sp00nznet/psprecomp.git" CACHE STRING "Upstream psprecomp Git URL")
set(PW_PSPRECOMP_COMMIT "3fe3fb1" CACHE STRING "Pinned upstream psprecomp commit SHA")

function(pw_locate_or_fetch_psprecomp OUT_SOURCE_DIR)
    set(_local_checkout "${CMAKE_CURRENT_LIST_DIR}/psprecomp")
    if(EXISTS "${_local_checkout}/CMakeLists.txt")
        message(STATUS "PW Native: Using local pinned psprecomp checkout at ${_local_checkout}")
        set(${OUT_SOURCE_DIR} "${_local_checkout}" PARENT_SCOPE)
        return()
    endif()

    include(FetchContent)
    FetchContent_Declare(
        psprecomp_upstream
        GIT_REPOSITORY "${PW_PSPRECOMP_REPO}"
        GIT_TAG "${PW_PSPRECOMP_COMMIT}"
        GIT_SHALLOW FALSE
    )
    FetchContent_Populate(psprecomp_upstream)
    set(${OUT_SOURCE_DIR} "${psprecomp_upstream_SOURCE_DIR}" PARENT_SCOPE)
endfunction()
