# Compatibility Matrix (PSP Static Recompiler, Runtime & Android Hardware)

> **Strict Verification Policy (5-Tier Taxonomy):**
> - `NOT_IMPLEMENTED` — No functional implementation exists yet.
> - `REQUIRES_INVESTIGATION` — Audited/scoped, but real game behavior or instruction coverage against `ULUS-10509` has not been established.
> - `PARTIALLY_IMPLEMENTED` — Core interfaces, tooling, or partial subsystem logic implemented and covered by synthetic/unit tests, but incomplete for game execution.
> - `IMPLEMENTED` — Complete subsystem implementation passing automated tests (not yet verified on actual `ULUS-10509` game binaries).
> - `VERIFIED_AGAINST_ULUS10509` — Verified end-to-end against a legitimately prepared `ULUS-10509` executable and runtime trace. **Synthetic tests must NEVER promote any entry to `VERIFIED_AGAINST_ULUS10509`.**

Currently, **zero** subsystems are `VERIFIED_AGAINST_ULUS10509` because no legitimately decrypted `ULUS-10509` executable has been analyzed or executed yet.

---

## 1. Host-Side PSP Static Recompiler & Analysis Toolchain (Phase 6A)

| Component | Source / Pinned Dependency | Status | Verification & Notes |
| :--- | :--- | :--- | :--- |
| Upstream Recompiler Integration | `sp00nznet/psprecomp` (MIT, pinned `3fe3fb1`, `/third_party/psprecomp.lock.json`) | `PARTIALLY_IMPLEMENTED` | Upstream audited (`/docs/PSPRECOMP_AUDIT.md`) and pinned for reproducible CMake/CI checkout. Not yet executed against decrypted `ULUS-10509` ELF. |
| Host PSP ELF/PRX Analysis CLI | `/tools/psp_analyzer` (`pw_psp_analyzer`, host-only C++20) | `IMPLEMENTED` | Parses ELF32 MIPS (`ET_EXEC`) & `ET_PSP_PRX` (`0xFFA0`), rejects encrypted `~PSP` (exit code `2`), parses `.lib.stub` NIDs & relocations, disassembles Allegrex/VFPU, detects delay-slot hazards & jump-table idioms, emits JSON/Markdown reports. Tested via synthetic fixtures (`test_psp_analyzer.cpp`, GitHub Actions `psp-recompiler-toolchain`). |
| Peace Walker Analysis Profile | `/game/peace_walker/profile/ulus10509_profile.json` | `PARTIALLY_IMPLEMENTED` | Clean-room rules, dynamic-module library watch list, and documented `manual_hints` schema implemented. Populating game-specific hints awaits local user analysis of a decrypted `ULUS-10509` ELF. |

---

## 2. PSP Compatibility Runtime Status (Phase 6A Boundary)

All unimplemented runtime APIs fail closed with `PspStatus::kErrUnsupported (-1001)` — never returning fake success (`kOk`).

| Subsystem | Module / Component | Status | Verification & Next Milestone |
| :--- | :--- | :--- | :--- |
| Runtime Boundary | Modular Interfaces (`psp_runtime_interface.*`) | `IMPLEMENTED` | Clean separation of CPU, Memory (including checked `readBytes`/`writeBytes`), Kernel, Filesystem, VFPU, GE, Audio, Timing with fail-closed `UnimplementedPspRuntime`. |
| Memory Bus | Real PSP Backing Memory Bus (`psp_memory_bus.*`, `psp_memory_map.*`) | `IMPLEMENTED` | Configurable PSP-1000 (32 MiB) & PSP-2000/3000 (64 MiB) Main RAM, 2 MiB VRAM (+ optional linear mirrors), 16 KiB Scratchpad; strict segment validation (no silent wraparound), cached/uncached alias consistency, little-endian checked U8/U16/U32/byte-span I/O. Covered by `pw_psp_memory_tests` (synthetic only; **NOT** `VERIFIED_AGAINST_ULUS10509`). See `/docs/PSP_MEMORY_ARCHITECTURE.md`. |
| Partition Allocator | Core Partition Block Allocator (`psp_partition_allocator.*`) & `SysMemUserForUser` | `PARTIALLY_IMPLEMENTED` | Deterministic `Low`/`High`/`FixedAddress` allocator with alignment, coalescing, exhaustion/fragmentation queries, invalid-free & double-free detection implemented and tested on synthetic partitions. Full PSP `SysMemUserForUser` kernel HLE syscalls (UID table, partitions 1..11, SDK quirks) scheduled for Phase 6B.2. |
| CPU | Allegrex MIPS32r2 Ops (`psp_cpu_ops.*`) & Static Recompilation | `PARTIALLY_IMPLEMENTED` | Deterministic Allegrex scalar helpers (`min`, `max`, `bitrev`, `wsbh`, `wsbw`, `seb`, `seh`, `rotr`) tested in `test_core.cpp`. Full `ULUS-10509` static code emission blocked on decrypted ELF analysis (Phase 6B/7). |
| VFPU | Vector/Matrix Unit (`psp_cpu_ops.*`, `IPspVfpuUnit`) | `REQUIRES_INVESTIGATION` | Reference `vadd.q`, `vdot.q`, `vi2f`, `vf2iz` helpers tested; full 128-register bank, prefix (`vpfxs`/`vpfxt`/`vpfxd`), and matrix ops require precision oracle diffing (Phase 6B.3). |
| Kernel | `ThreadManForUser` (`IPspKernelService`) | `NOT_IMPLEMENTED` | Interface defined (fail-closed). Cooperative/native thread scheduler, semaphores, event flags, callbacks scheduled for Phase 6B.2. |
| Filesystem | `IoFileMgrForUser` (`IPspFilesystemService`) | `NOT_IMPLEMENTED` | Android SAF ISO9660/PARAM.SFO validator is implemented & JVM-tested; runtime PSP FD table & async I/O scheduled for Phase 6B.2. |
| Graphics | `sceGe_user` (`IPspGeService`) | `NOT_IMPLEMENTED` | Native Android Vulkan 1.0/1.1 + OpenGL ES 3.0/2.0 testbeds implemented; GE command list translation scheduled for Phase 7–8. |
| Display | `sceDisplay` (VBlank & 20 FPS Cadence) | `NOT_IMPLEMENTED` | Android display refresh probe & frame pacing built; PSP VBlank sync scheduled for Phase 7–8. |
| Audio | `sceAudio` / `sceSasCore` (`IPspAudioService`) | `NOT_IMPLEMENTED` | Interface defined (fail-closed); native AAudio/Oboe mixer planned for Phase 10. |
| Media Engine | `sceAtrac3plus` / `sceMpeg` | `REQUIRES_INVESTIGATION` | Requires clean-room ATRAC3+ software decoder evaluation for `BGM.PDT` & voice streams. |
| Input | `sceCtrl` (Gamepad + Touch Overlay) | `NOT_IMPLEMENTED` | Planned for Phase 10. |
| System | `sceUtility` (Savedata, MsgDialog, Osk) | `NOT_IMPLEMENTED` | Planned for Phase 10. |
| Network | `sceNetAdhoc` / Infrastructure | `NOT_IMPLEMENTED` | Offline stub first; multiplayer deferred past single-player stability. |

---

## 3. Android Hardware Testing Matrix (Device Verification Log)

*All rows below await physical-device execution and measurement by the developer/testers.*

| Category | Target Hardware / Reference Device | SoC / GPU Vendor | Android Version | GPU Driver | APK Install | Vulkan Testbed | GLES Fallback | ISO Validator | Notes |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| Mid-Range / Dev Device | POCO X6 Pro | MediaTek Dimensity 8300-Ultra / ARM Mali-G615 MC6 | Pending Test | Pending | Untested | Untested | Untested | Untested | Primary initial physical test device |
| Flagship Snapdragon | TBD (e.g. Galaxy S24 / Pixel / OnePlus) | Qualcomm Snapdragon / Adreno 7xx | Pending Test | Pending | Untested | Untested | Untested | Untested | Verify Adreno Vulkan 1.3 & 120Hz pacing |
| Samsung Exynos | TBD (e.g. Galaxy S24 Exynos) | Exynos / Samsung Xclipse (RDNA) | Pending Test | Pending | Untested | Untested | Untested | Untested | Verify AMD/Xclipse PCI ID `0x1002` path |
| Google Tensor | TBD (Pixel 7/8/9) | Tensor / ARM Mali / Immortalis | Pending Test | Pending | Untested | Untested | Untested | Untested | Verify Thermal API & Mali swapchain |
| Entry-Level / Budget | TBD (PowerVR / older Mali) | Imagination PowerVR / Mali-G52 | Android 8.0–11 | Pending | Untested | Untested | Untested | Untested | Verify automatic OpenGL ES fallback & resolution gating |
| Android Tablet | TBD (10"+ Landscape) | Any ARM64 | Pending Test | Pending | Untested | Untested | Untested | Untested | Verify adaptive NavigationRail & aspect ratio |
