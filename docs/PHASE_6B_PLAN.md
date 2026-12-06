# Phase 6A Blockers & Phase 6B Implementation Plan

## 1. Remaining Executable-Analysis Blockers for `ULUS-10509`

Before any subsystem can move toward `VERIFIED_AGAINST_ULUS10509`, the following concrete blockers remain:

1. **Encrypted `~PSP` `EBOOT.BIN` Input Blocker (Primary):**
   - Original retail `ULUS-10509` UMD/ISO media stores `PSP_GAME/SYSDIR/EBOOT.BIN` as a Sony KIRK-encrypted `~PSP` PRX.
   - `pw_psp_analyzer` intentionally rejects `~PSP` inputs with exit code `2` and contains zero proprietary decryption keys or bypass mechanisms.
   - **Action required by developer locally:** Prepare a legitimately decrypted `ULUS-10509` ELF/PRX outside the repository and run:
     ```bash
     ./build-psp-analyzer/pw_psp_analyzer analyze /path/to/local/decrypted_ulus10509.elf \
       --profile game/peace_walker/profile/ulus10509_profile.json \
       --redact-addresses \
       --out-json local_ulus10509_report.json \
       --out-md local_ulus10509_report.md
     ```
2. **Dynamic PRX Overlays (`ModuleMgrForUser` / `sceUtility`):**
   - Peace Walker loads additional PRX modules at runtime (audio/codec/network/overlays). Once the main decrypted ELF is analyzed, every imported module and PRX relocation section (`SHT_PRXRELOC` `0x700000A0` / `0x700000A1`) must be inventoried.
3. **Indirect Control Flow & Jump Tables:**
   - Static recompilation (`sp00nznet/psprecomp`) requires complete jump-table target discovery and runtime dispatch entries for virtual/function-pointer calls (`jalr` / non-`$ra` `jr`). Local manual hints will be needed in a developer-local profile once real `ULUS-10509` indirect sites are enumerated.
4. **VFPU Precision & Matrix/Prefix Semantics:**
   - Peace Walker's 3D skinning, animation, and camera pipelines rely heavily on VFPU prefix registers (`vpfxs`, `vpfxt`, `vpfxd`) and 4x4 matrix instructions (`vmmul`, `vtfm4`, `vhtfm4`). Upstream `psprecomp` VFPU coverage must be verified instruction-by-instruction against an external behavioral reference (PPSSPP / real PSP hardware) without incorporating GPL code.
5. **MediaEngine / ATRAC3+ Audio Modules:**
   - `BGM.PDT` and dialogue tracks depend on `sceAtrac3plus` / `sceMpeg`. Clean-room software decoding must be evaluated separately from CPU recompilation.

---

## 2. Phase 6B Plan: PSP Memory, Kernel & VFPU Runtime Integration

Phase 6B builds directly on the Phase 6A fail-closed `PspRuntimeContext` boundary (`/native/psp_runtime/psp_runtime_interface.h`) without disturbing the Android Vulkan/GLES launcher or linking host tools into the APK:

### Milestone 6B.1 — Real 32/64 MB PSP Backing Memory Bus & Partition Allocator (`IMPLEMENTED` — Synthetic Tests Only)
- Implemented `PspMemoryBus` (`native/psp_runtime/psp_memory_bus.*`) with configurable `PspHardwareProfile` (`PSP-1000` 32 MiB and `PSP-2000/3000` 64 MiB Main RAM, 2 MiB VRAM with optional linear mirror window, 16 KiB Scratchpad).
- Enforced strict Allegrex upper-segment validation (`KU0`, `KU1`, `KSEG0`, `KSEG1`; explicit rejection of `0x20..`, `0x60..`, `0xC0..`, `0xE0..` without wraparound), natural alignment checks, explicit little-endian U8/U16/U32 access, and overflow-safe byte-span I/O (`std::span`).
- Implemented deterministic `PspPartitionAllocator` (`native/psp_runtime/psp_partition_allocator.*`) with `Low`/`High`/`FixedAddress` placement, power-of-two alignment, coalescing on free, exhaustion/fragmentation stats, invalid-free, and double-free detection.
- Added host C++20 unit test suite `native/tests/test_psp_memory.cpp` (`pw_psp_memory_unit_tests`) and verified documentation in `/docs/PSP_MEMORY_ARCHITECTURE.md`.
- **Remaining in 6B.2:** Full `SysMemUserForUser` kernel syscall/UID layer (partition IDs 1..11, SDK version quirks, thread locking) and hardware VRAM mirror depth-unswizzling.

### Milestone 6B.2 — Kernel Core & Filesystem Bridge (`IPspKernelService`, `IPspFilesystemService`)
- Implement `ThreadManForUser` primitives on top of a deterministic cooperative scheduler (matching `psprecomp`'s cooperative yield model first, with optional native thread mapping later):
  - `sceKernelCreateThread`, `sceKernelStartThread`, `sceKernelExitThread`, `sceKernelDelayThread`, `sceKernelSleepThread(CB)`
  - Semaphores (`Create/Wait/Signal/Delete`), EventFlags (`Create/Set/Wait/Clear/Delete`), Mutexes, and Callbacks (`CreateCallback`, `CheckCallback`).
- Implement `IoFileMgrForUser` virtual filesystem (`disc0:/` backed by read-only ISO9660 reader, `ms0:/PSP/SAVEDATA/` mapped to Android app-private storage, FD table with `sceIoOpen`, `sceIoRead`, `sceIoWrite`, `sceIoLseek`, `sceIoClose`, `sceIoGetstat`).
- Keep every unimplemented NID strictly fail-closed (`PspStatus::kErrUnsupported`) with structured logging of missing `(library, nid)` pairs.

### Milestone 6B.3 — Full VFPU Register Bank & Oracle Validation (`IPspVfpuUnit`)
- Implement the 8x4x4 (128-float) VFPU register file, `vpfxs`/`vpfxt`/`vpfxd` prefix state machine (swizzle, abs, neg, constant injection, write mask, saturation), condition code register (`CC[0..5]`), and matrix multiply/transform ops (`vmmul`, `vtfm`, `vhtfm`, `vdot`, `vcrs`, `vmov`, `vscl`, `vrcp`, `vrsq`, `vsin`, `vcos`, `vi2f`, `vf2i*`).
- Validate edge cases (NaN, signed zero, prefix consumption after non-prefix instructions, matrix transpose addressing) via deterministic C++20 host tests compared against external PSP/PPSSPP behavioral test vectors.

### Milestone 6B.4 — Upstream `psprecomp` Runtime Adapter Layer
- Bridge the pinned `sp00nznet/psprecomp` (`3fe3fb1`) emitted C11 functions to `pw::psp::PspRuntimeContext` via a clean adapter so statically recompiled synthetic MIPS programs can execute end-to-end inside host CTest before attempting any real `ULUS-10509` boot bring-up in Phase 7.
