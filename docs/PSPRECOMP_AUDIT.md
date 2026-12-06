# Phase 6A Upstream Audit: `sp00nznet/psprecomp`

**Audited Repository:** `https://github.com/sp00nznet/psprecomp`  
**Pinned Upstream Commit:** `3fe3fb1` (*"runtime, emitter: WTF from its title screen into a game"*)  
**Prior Release Milestone:** `14749c1` (*v0.6.0 "Open House"*)  
**License:** MIT License (clean-room boundary; zero GPL/PPSSPP code, zero Sony firmware or keys)  
**Pinning Mechanism:** `/third_party/psprecomp.lock.json` + `/third_party/fetch_psprecomp.cmake` + CI detached checkout verification (`git rev-parse HEAD` verified against prefix `3fe3fb1`).

---

## 1. Build Requirements & Portability

- **Language:** Standard C11 throughout both the recompiler CLI (`allegrexrecomp`) and runtime library (`psprecomp`).
- **Build System:** CMake 3.16+.
- **External Dependencies:** None out of the box (links only standard C library + `libm` on Unix for VFPU math).
- **Host OS Support:** Linux, macOS, Windows (GCC, Clang, MSVC).
- **Android Compatibility:** The C11 runtime core (`cpu.c`, `mem.c`, `vfpu.c`, `dispatch.c`) is portable to Android NDK Clang (ARM64-v8a / ARMv7) without POSIX/desktop UI lock-in, while graphics/audio/input backends remain isolated behind host interfaces.

---

## 2. Allegrex MIPS32r2 Instruction Coverage

- **Supported Core:** Standard MIPS32r2 integer ALU, load/store (`lw`/`sw`/`lh`/`lb`/`lwl`/`lwr`/`swl`/`swr`), multiply/divide (`HI`/`LO`), FPU (COP1 single-precision), Allegrex extensions (`min`, `max`, `bitrev`, `wsbh`, `wsbw`, `seb`, `seh`, `ext`, `ins`, `rotr`, `madd`/`msub`), branch delay slots, tail jumps, `jr`/`jalr` target capture prior to delay-slot execution, and `jal .+8` get-PC idiom handling.
- **Function Discovery:** Seeds from entry point, direct `jal` targets, and `lui + addiu/ori` code-pointer harvesting (capturing thread entry points passed to `sceKernelCreateThread`).
- **Gaps / Risk for Peace Walker:** Commercial C++ titles with heavy virtual dispatch tables (`vtable`), complex switch jump tables, and dynamically loaded `.prx` overlays still require manually authored per-title hints and iterative bring-up verification.

---

## 3. VFPU Coverage

- Implemented in `src/vfpu.c` supporting 128 single-precision VFPU registers with matrix/vector bank aliasing (`S`/`P`/`T`/`Q`/`M`), prefix/swizzle modifiers, vector load/store (`lv.s`, `sv.s`, `lv.q`, `sv.q`), and integer/float conversion scaling (`vi2f`, `vf2iz`, `vf2in`, `vf2iu`, `vf2id`) calibrated against real PSP-3000 hardware.
- **Peace Walker Risk:** Peace Walker uses VFPU heavily for skeletal skinning, camera interpolation, and physics transforms. Every VFPU instruction class encountered in `ULUS-10509` must be audited against hardware/PPSSPP oracle outputs before marking verified.

---

## 4. ELF & PRX Container Support

- `allegrexrecomp` supports inspecting ISO9660 -> PBP -> PRX/ELF layers (`info`, `ls`, `extract`, `dis`, `cover`, `funcs`, `emit`) and splitting large binaries into multiple C translation units.
- **Encryption Blocker:** Contains no Sony KIRK keys. Retail encrypted `~PSP` binaries (such as retail `ULUS-10509` `EBOOT.BIN`) cannot be disassembled or recompiled until legitimately decrypted by the user outside this repository.

---

## 5. Runtime APIs & Threading

- **Core Runtime:** `src/cpu.c`, `src/mem.c` (flat memory map with cache-mirror collapsing), `src/dispatch.c` (address-to-function dispatch table & stack-pointer imbalance history `psp_sp_hist`), `src/traps.c` (rate-limited unimplemented syscall trapping).
- **HLE Stubs (`src/hle/`):** Early bring-up implementations for `sysmem`, `threadman`, `display`, `ge`, `sascore`, `iofilemgr`, `power`, and `intrman`.
- **Threading:** Default inline single-threaded execution model, plus opt-in cooperative host threading (`-DPSPRECOMP_REAL_THREADS=ON`) using a CPU baton-passing design for blocking kernel calls (`sceKernelStartThread`, `sceKernelSleepThread`, `sceKernelSleepThreadCB`).

---

## 6. Known Limitations for *Metal Gear Solid: Peace Walker* (`ULUS-10509`)

1. **Unverified on Peace Walker:** Upstream progress (`v0.6.0` / `3fe3fb1`) targets early bring-up games (*Killzone: Liberation*, *WTF*); Peace Walker has **not** been tested or verified upstream.
2. **No Media Engine (`sceAtrac3plus` / `sceMpeg`):** Peace Walker streams extensive ATRAC3+ music (`BGM.PDT`) and voice briefings.
3. **No Mobile Vulkan / OpenGL ES GE Renderer:** Upstream graphics HLE is desktop-oriented and incomplete; PW Native provides its own Vulkan primary + OpenGL ES fallback rendering foundation.
4. **No Encrypted Savedata / `sceUtility` Dialog Parity:** Required for playable campaign progression (Phase 10).
5. **No Upstream CTest Suite Guarantee:** Upstream root `CMakeLists.txt` does not define a comprehensive CTest suite; PW Native adds its own deterministic host C++20 test suite (`tools/psp_analyzer/tests/test_psp_analyzer.cpp`) and runtime boundary tests (`native/tests/test_core.cpp`).
