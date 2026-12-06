# Changelog

All notable changes to the **Peace Walker Native Android Port** foundation are documented here.

## [0.2.1-phase6b1] — Phase 6B.1: Real PSP Backing Memory Bus & Partition Allocator

### Added
- **Verified PSP Hardware Profiles & Segment Translation (`native/psp_runtime/psp_memory_map.*`):**
  - Added configurable `PspHardwareProfile` (`makePsp1000Profile()` 32 MiB Main RAM and `makePsp2000Profile()` 64 MiB Main RAM, 2 MiB VRAM with optional linear mirror toggle, 16 KiB Scratchpad toggle, kernel-segment alias toggle, and natural alignment toggle).
  - Hardened virtual segment translation to explicitly reject illegal upper segments (`0x20..`, `0x60..`, `0xC0..`, `0xE0..`) so invalid addresses never silently wrap into valid physical memory.
- **Real PSP Backing Memory Bus (`native/psp_runtime/psp_memory_bus.*`):**
  - Extended `IPspMemoryBus` with `readBytes`/`writeBytes` (`std::span`) and const `translateToHostPointer`.
  - Implemented `PspMemoryBus` with checked little-endian U8/U16/U32 access, natural alignment enforcement (`kErrUnalignedAccess`), overflow-safe byte-span bounds checking, and cached/uncached alias consistency.
- **Deterministic Partition Allocator (`native/psp_runtime/psp_partition_allocator.*`):**
  - Implemented `PspPartitionAllocator` integrated with `PspMemoryBus` supporting `Low`/`High`/`FixedAddress` allocation, power-of-two alignment, zero-on-allocate, coalescing free list, fragmentation queries, invalid-free (`kErrInvalidBlockId`), and double-free (`kErrDoubleFree`) detection.
- **Host Unit Tests & Documentation:**
  - Added `native/tests/test_psp_memory.cpp` (`pw_psp_memory_unit_tests` in CMake/CTest and GitHub Actions `native-cpp-unit-tests`).
  - Documented verified memory map, references, API, and remaining limitations in `/docs/PSP_MEMORY_ARCHITECTURE.md`.

## [0.2.0-phase6a] — Phase 6A: PSP Static Recompiler Integration

### Added
- **Upstream Audit & Reproducible Pinning:**
  - Audited MIT-licensed `sp00nznet/psprecomp` and recorded full findings in `/docs/PSPRECOMP_AUDIT.md`.
  - Pinned upstream commit `3fe3fb1` via `/third_party/psprecomp.lock.json` and `/third_party/fetch_psprecomp.cmake` (never tracking a moving branch).
- **Standalone Host-Side PSP Analysis Toolchain (`/tools/psp_analyzer`):**
  - Built independent host-only C++20 CMake project (`pw_psp_analyzer`, explicitly blocked from Android APK linkage).
  - Implemented bounds-checked ELF32 MIPS (`ET_EXEC`) and `ET_PSP_PRX` (`0xFFA0`) loader (`elf_loader.*`) with `.lib.stub` NID resolution, relocation reporting, and explicit rejection of encrypted `~PSP` binaries (exit code `2`).
  - Implemented Allegrex MIPS32r2 + COP1 + VFPU decoder (`allegrex_decoder.*`) and analyzer (`analyzer.*`) with function discovery, PIC `jal .+8` handling, delay-slot hazard detection, jump-table heuristic, indirect control-flow tracking, VFPU coverage, and JSON/Markdown report generation with address redaction.
  - Added clean-room synthetic ELF/PRX fixture generator and CTest unit tests (`tests/test_psp_analyzer.cpp`).
- **Peace Walker `ULUS-10509` Profile (`/game/peace_walker/profile/ulus10509_profile.json`):**
  - Created clean-room game profile with dynamic module library watch list and documented `manual_hints` schema (zero proprietary binaries, keys, or game addresses).
- **PSP Runtime Boundary (`/native/psp_runtime`):**
  - Added modular runtime interfaces (`psp_runtime_interface.*`) separating CPU, Memory, Kernel, Filesystem, VFPU, GE, Audio, and Timing with fail-closed `UnimplementedPspRuntime` returning `PspStatus::kErrUnsupported`.
  - Added deterministic Allegrex & VFPU reference ops (`psp_cpu_ops.*`) and expanded `native/tests/test_core.cpp`.
- **CI & Verification Taxonomy:**
  - Added `psp-recompiler-toolchain` job in `/.github/workflows/android-ci.yml` to checkout & build pinned `psprecomp`, build & test `pw_psp_analyzer`, verify encrypted `~PSP` exit code `2`, and upload synthetic analysis report artifacts.
  - Updated `/docs/COMPATIBILITY_MATRIX.md` to the strict 5-tier taxonomy (`NOT_IMPLEMENTED` through `VERIFIED_AGAINST_ULUS10509`) and added `/docs/PHASE_6B_PLAN.md`.

## [0.1.0-foundation] — Phases 1, 4 & 5 Foundation (Initial Milestone)

### Added
- **Phase 1 (Feasibility & Audit):**
  - Audited `sp00nznet/psprecomp` (MIT), `Jayveer/Chrysalis` (MIT), `psp-re.github.io`, Android Frame Pacing (Swappy, Apache-2.0), and established strict clean-room oracle boundary with PPSSPP (GPL-2.0).
  - Documented `ULUS-10509` ISO/PRX/ELF/archive structure and universal Android GPU architecture in `/docs/FEASIBILITY_AND_ARCHITECTURE.md`.
- **Phase 2 Tooling (ISO Validator):**
  - Implemented zero-permission Android SAF read-only ISO9660, `PARAM.SFO`, `EBOOT.BIN` (`~PSP` vs `\x7FELF` MIPS), and SHA-256 validator in `PspIsoInspector.kt` with JVM unit tests (`PspIsoInspectorTest.kt`).
- **Phase 4 (Native Android NDK/CMake Foundation):**
  - Created C++20 `native/CMakeLists.txt` supporting both Android NDK (`arm64-v8a`, `armeabi-v7a`, `x86_64`) and host Linux/desktop CTest builds.
  - Added PSP 64MB memory map & address translator (`native/psp_runtime/psp_memory_map.*`), universal GPU vendor classifier (`native/core/engine_types.*`), and tile-aligned dynamic resolution scaler (`native/graphics/dynamic_resolution/resolution_scaler.*`).
  - Added safe JNI bridge (`native/jni/pw_jni_bridge.cpp` <-> `NativeBridge.kt`).
- **Phase 5 (Vulkan & OpenGL ES Fallback Test Renderer):**
  - Implemented dynamic `dlopen("libvulkan.so")` Vulkan 1.0/1.1 backend (`native/graphics/vulkan/vulkan_backend.*`) with real physical device probing and animated swapchain calibration rendering.
  - Implemented EGL 1.4 + OpenGL ES 3.0/2.0 fallback backend (`native/graphics/opengles/gles_backend.*`) with live GLSL calibration shader.
  - Built Jetpack Compose tactical launcher UI (`Home`, `Renderer`, `Game Data`, `Config`, `Diagnostics`) with live Canvas Performance Overlay, adaptive `NavigationBar`/`NavigationRail`, and DataStore persistence.
- **CI & Testing:**
  - Added `.github/workflows/android-ci.yml` covering proprietary-file guard, host C++20 CTest, Android JVM/Robolectric tests, ARM64 debug/release builds, and optional ARMv7 build.
  - Added `/docs/COMPATIBILITY_MATRIX.md` and `/docs/DEVICE_TESTING_GUIDE.md`.

### Known Incomplete / Deferred to Future Phases
- Peace Walker executable decryption, `psprecomp` Allegrex/VFPU static recompilation (Phase 3/7).
- PSP Kernel/ThreadMan/SysMem/IoFileMgr/GE/Audio/Input runtime execution (Phases 6–10).
- Physical hardware verification across Adreno, Mali (POCO X6 Pro), Xclipse, and PowerVR devices (Phase 12).
