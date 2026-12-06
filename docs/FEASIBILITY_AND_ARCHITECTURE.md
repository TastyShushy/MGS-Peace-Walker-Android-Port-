# Technical Feasibility, Dependency Audit & Universal Android Architecture

**Target Title:** Metal Gear Solid: Peace Walker — USA PSP Edition (`ULUS-10509`)  
**Target Platform:** Android 8.0+ (API 26+; builds cleanly against minSdk 24 / targetSdk 36)  
**Primary Architecture:** ARM64-v8a (Optional: `armeabi-v7a`, Host/Emulator: `x86_64`)  
**Current Project Milestone:** Phase 1–5 Foundation (Analysis, NDK/CMake Setup, Vulkan + OpenGL ES Testbed, ISO Validator)

---

## 1. Executive Feasibility Summary

Building a genuine native Android port of *Metal Gear Solid: Peace Walker* (`ULUS-10509`) via Allegrex MIPS static recompilation is **technically feasible over a multi-phase engineering roadmap**, provided four core engineering realities are respected:

1. **Executable Decryption Boundary:** Retail PSP `EBOOT.BIN` executables are encrypted with Sony's KIRK hardware crypto engine (`~PSP` header). Static analysis and recompilation require a legally decrypted user-supplied ELF binary; no proprietary keys or binaries may exist in this repository.
2. **Dynamic Control Flow & VFPU Complexity:** Static recompilation (`sp00nznet/psprecomp`) can translate standard Allegrex MIPS32r2 code and VFPU instructions into portable C11, but commercial late-generation PSP titles like *Peace Walker* rely heavily on jump tables, function pointers, C++ vtables, dynamically loaded `.prx` modules, and dense VFPU skinning/camera matrix pipelines that require iterative per-title discovery hints and oracle diffing.
3. **Simulation Rate vs. Presentation Rate:** *Peace Walker* runs gameplay natively at **20 FPS** on PSP hardware (`sceDisplayWaitVblankStart` cadence tied to animation/physics logic). Increasing presentation FPS to 60/120 Hz will NOT safely accelerate game simulation without dedicated Phase 8–11 reverse engineering of delta-time hooks.
4. **Media Engine & Audio (`ATRAC3+`):** *Peace Walker* streams extensive voice acting, briefing tapes, and `BGM.PDT` music via Sony's Media Engine (`sceAtrac3plus`, `sceMpeg`). A clean software decoding backend (e.g., FFmpeg LGPL-2.1 dynamic library or standalone clean decoder) must be integrated in Phase 10.

---

## 2. Upstream Project & Dependency Audit

| Dependency / Reference | Repository / Source | License | Build Requirements | Supported OS | Status & Reusable Components | Missing Functionality & Limitations | Android Integration Difficulty |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **PSPRecomp** | `github.com/sp00nznet/psprecomp` (active `main` branch; C11 toolkit) | **MIT** | C11 compiler, CMake 3.16+, `libm`; zero third-party deps | Linux, macOS, Windows (runtime portable to Android NDK) | `allegrexrecomp` CLI (ISO9660/PBP/PRX/ELF parser, Allegrex MIPS + VFPU C11 emitter), `psprecomp` runtime (`vfpu.c`, flat memory map, basic HLE stubs `sysmem`, `threadman`, `ge`, `display`, `iofilemgr`, `sascore`), optional `-DPSPRECOMP_REAL_THREADS=ON` | Tested primarily on early bring-up titles (e.g. *Killzone: Liberation*). **Not proven on Peace Walker.** Requires manual hints for indirect jumps/vtables, lacks full Media Engine (`sceAtrac3plus`/`sceMpeg`), lacks full GE Vulkan/GLES mobile renderer, contains no KIRK keys. | **Medium**: C11 runtime compiles cleanly under Android NDK Clang, but graphics/audio/input backends must be written natively for Android. |
| **Chrysalis** | `github.com/Jayveer/Chrysalis` (C++11 CLI tool) | **MIT** (Copyright 2021 Jayveer Kathwadia) | C++11 compiler (GCC/Clang/MSVC), Zlib | Windows, Linux, macOS | Format documentation & reference extractor for Peace Walker `SLOT.DAT` (requires `SLOT.KEY`) and `STAGEDAT.PDT` (PSP & PS3 variants) | CLI offline extraction tool only; does not handle runtime streaming, encrypted `EBOOT.BIN`, or `BGM.PDT` playback. | **Low (Offline Tooling / Format Reference)**: Useful in Phase 2/7 for inspecting asset layouts without bundling extracted assets. |
| **PSP RE HQ** | `psp-re.github.io/quickstart/` | Community Docs | N/A (Documentation) | Cross-platform | Authoritative reference for PRX/ELF structure, NID resolution (`nidcracker`), Ghidra/IDA loaders, KIRK overview | Reference guides only; not a runtime library. | **N/A (Documentation Reference)** |
| **Android NDK / Vulkan Headers / EGL / GLES** | Android NDK (r27+) | **Apache-2.0** | Android SDK, NDK, CMake 3.22.1+ | Linux, macOS, Windows host -> Android target | Native C++20 compilation, `ANativeWindow`, `<vulkan/vulkan.h>`, EGL 1.4, OpenGL ES 2.0/3.x | Vulkan availability varies by OEM driver quality; must dynamically load `libvulkan.so` via `dlopen()`. | **Native (Built-in)** |
| **Android Frame Pacing (Swappy)** | `androidx.games:games-frame-pacing:2.1.3` (Google Maven) | **Apache-2.0** | Gradle + AGP `buildFeatures.prefab = true` | Android (API 19+) | Production frame pacing for Vulkan and OpenGL ES on variable refresh displays | Requires Prefab native linkage; Phase 5 uses universal `ANativeWindow_setFrameRate` + FIFO/SteadyClock first, with Swappy scheduled for Phase 11. | **Low–Medium** |
| **PPSSPP** *(Oracle Only)* | `github.com/hrydgard/ppsspp` | **GPL-2.0** | N/A — **NEVER linked or copied** | Desktop/Android | External behavior & frame-capture oracle ONLY to validate rendering, VFPU rounding, and timing | **Strict Clean-Room Boundary:** Zero source files may be copied into an MIT/Apache codebase. | **Forbidden in App** |

---

## 3. Expected `ULUS-10509` Executable & Archive Format Analysis

A legitimate USA PSP dump of *Metal Gear Solid: Peace Walker* (`ULUS-10509`) uses standard ISO9660 (2048-byte sectors, Primary Volume Descriptor at LBA 16 / `0x8000`) with the following expected layout:

- `PSP_GAME/PARAM.SFO`: `\x00PSF` binary key-value metadata (`DISC_ID = ULUS10509`, `MEMSIZE = 1` indicating 64 MB PSP-2000/3000 extended RAM mode, `PSP_SYSTEM_VER = 6.20`).
- `PSP_GAME/SYSDIR/EBOOT.BIN`: Retail Sony KIRK-encrypted relocatable PRX (`~PSP` magic bytes `0x7E 0x50 0x53 0x50`). Must be decrypted to a standard little-endian 32-bit MIPS ELF (`\x7FELF`, `e_machine = EM_MIPS (8)`) before `allegrexrecomp` or Ghidra disassembly can inspect code sections (`.text`, `.rodata`, `.data`, `.bss`, `.lib.stub` import tables).
- `PSP_GAME/SYSDIR/BOOT.BIN`: Present on some UMDs (often zeroed on late retail discs; `EBOOT.BIN` is authoritative).
- `PSP_GAME/USRDIR/`:
  - `SLOT.DAT` + `SLOT.KEY`: Encrypted/compressed stage & resource slot tables (documented by `Jayveer/Chrysalis`).
  - `STAGEDAT.PDT`: Packed stage geometry, textures, scripts, and mission resources.
  - `BGM.PDT` / voice archives: ATRAC3+ music and codec audio streams.
  - Optional data-install archives (`DATA.BIN` / install packs) used on PSP Memory Stick to speed up UMD reads.

Our Android **ISO Validator** (`PspIsoInspector.kt`) inspects these structures read-only via zero-permission Android Storage Access Framework (`OpenDocument`), detects encryption state (`~PSP` vs `\x7FELF`), verifies `ULUS10509`, and computes real SHA-256 digests.

---

## 4. Major PSP Runtime Requirements (Phases 6–10)

1. **CPU & Static Recompilation:** Allegrex MIPS32r2 integer/FPU instructions, branch delay slots, unaligned load/store (`lwl`/`lwr`/`swl`/`swr`), `min`/`max`/`bitrev`/`wsbh`, plus full VFPU 128-register bank aliasing (`S`/`P`/`T`/`Q`/`M` views) and prefix modifiers.
2. **Memory Architecture (64 MB Slim Mode):** Flat physical map — Scratchpad (`0x00010000`, 16 KiB), VRAM (`0x04000000`, 2 MiB mirrored across 8 MiB), User Main RAM (`0x08000000–0x0BFFFFFF`, 64 MiB), uncached mirror bit (`0x40000000`). Implemented and unit-tested in `native/psp_runtime/psp_memory_map.cpp`.
3. **Kernel & Threading (`ThreadManForUser`, `SysMemUserForUser`):** Preemptive/cooperative thread scheduling, semaphores, event flags, lightweight mutexes, alarms/vtimers, kernel callbacks (`sceKernelCheckCallback`).
4. **Graphics Engine (`sceGe_user`, `sceDisplay`):** PSP GE display-list command buffer parser (vertex formats, morph weights, skinning matrices, CLUT palettes, swizzled textures, alpha/stencil/fog/lighting pipeline) translated to modern Vulkan/OpenGL ES shaders.
5. **Audio & Media Engine (`sceAudio`, `sceSasCore`, `sceAtrac3plus`, `sceMpeg`):** Multi-channel PCM mixing over Android AAudio/Oboe plus ATRAC3+ streaming decode.
6. **Input & Saves (`sceCtrl`, `sceUtility`):** Dual-analog camera remapping (Peace Walker's face-button camera), Bluetooth/USB gamepad + customizable touch layout, and encrypted savedata handling.

---

## 5. Universal Android Architecture (Non-Device-Specific)

```text
Kotlin / Jetpack Compose Layer (app/)
 ├── MainActivity (Adaptive NavigationBar / NavigationRail + Immersive Landscape Host)
 ├── LauncherViewModel (MVVM StateFlow + Live Telemetry Polling + DataStore Settings)
 ├── PspIsoInspector (SAF Read-Only ISO9660 / PARAM.SFO / ELF-PRX / SHA-256 Validator)
 └── NativeBridge (Safe JNI wrapper with graceful UnsatisfiedLinkError handling)
            │
            ▼  JNI (pw_jni_bridge.cpp)
Native C++20 Engine (native/)
 ├── core/NativeEngine (Dedicated render thread, steady_clock + ANativeWindow_setFrameRate)
 ├── graphics/IGraphicsBackend
 │    ├── vulkan/VulkanBackend (Dynamic dlopen libvulkan.so -> VK 1.0/1.1 Swapchain & Probe)
 │    ├── opengles/OpenGLESBackend (EGL 1.4 + GLES 3.0/2.0 GLSL Fallback & Probe)
 │    └── dynamic_resolution/ResolutionScaler (GPU-gated tiers & 16px tile alignment)
 └── psp_runtime/ (Allegrex 64MB memory map & HLE module status registry)
```

### Universal GPU Compatibility Guarantees
- **Zero hard-link to `libvulkan.so`:** Loaded at runtime via `dlopen("libvulkan.so")` with `VK_NO_PROTOTYPES`. If absent or swapchain fails, `NativeEngine` seamlessly falls back to `OpenGLESBackend` (EGL 1.4 + GLSL ES 1.00 compatible with both ES 2.0 and ES 3.x).
- **Vendor-Agnostic Probing:** Detects PCI Vendor ID & renderer strings for Qualcomm Adreno (`0x5143`), ARM Mali/Immortalis (`0x13B5`), Samsung Xclipse (`0x1002`), Imagination PowerVR (`0x1010`), NVIDIA Tegra (`0x10DE`), and Software SwiftShader (`0x1AE0`).
- **Capability-Gated UI:** Resolution tiers (`480x272` to `4K`), anisotropic filtering, and FPS targets (`30` to `120 FPS`) are dynamically enabled or marked **UNAVAILABLE** with explicit reasons based on queried `maxImageDimension2D`, device-local GPU memory budget, and `Display.supportedModes`.
