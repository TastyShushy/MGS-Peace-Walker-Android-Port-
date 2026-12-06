# Yakumo Static Recompilation Integration Plan (ULUS-10509)

## 1. Part 01 Audit Summary (`TeamGDB/Yakumo`)

Part 01 of 18 (`MGS_Peace_Walker_SOURCE_PART_01_of_18`) contains Yakumo's root build configuration (`CMakeLists.txt`), license/provenance documentation (`LICENSE`, `docs/ARCHITECTURE.md`, `docs/PROFILE_GUIDE.md`, `docs/SOURCE_PROVENANCE.md`), CI workflows, branding SVGs, and `configs/nids.csv`. **No C/C++ source files are present in Part 01.**

### Verified Architectural Findings
- **Game-Neutral Static Recompilation Core (`psprecomp_core` — MIT License):**
  - `include/psprecomp/*` and `src/` (`decoder.cpp`, `deflate.cpp`, `elf32.cpp`, `guest_memory.cpp`, `interpreter.cpp`, `nid_registry.cpp`, `program_analysis.cpp`, `runtime.cpp`, `sha256.cpp`).
  - Host CLI tools (`tools/`): `psp_analyze` (`analyzer_main.cpp`), `psp_recomp` (`codegen_main.cpp`), `dump_function` (`dump_function.cpp`).
  - Shared PSP NID registry: `configs/nids.csv` (**integrated into `/configs/nids.csv` and wired into `pw_psp_analyzer --nids` in this turn**).
  - Bounded Allegrex interpreter fallback (`src/interpreter.cpp`) for uncovered paths / dynamically loaded PRX modules.
- **Title-Specific Isolation (`profiles/<name>/`):**
  - Yakumo selects a game profile at CMake configure time via `-DPSPRECOMP_PROFILE=<name>`.
  - `profiles/mhp3rd/` contains Monster Hunter Portable 3rd HD Ver. (`NPJB-40001`) hooks, `DATA.BIN` obfuscation/loader logic, 355 `MWo3` overlays, hardcoded `NPJB-40001` guest addresses, and MHP3rd UI/translation overlays.
  - Most generic host subsystems (Vulkan GE renderer, PSP HLE kernel/IO/audio/savedata/input) currently live inside `profiles/mhp3rd/host/` and must be audited line-by-line (Parts 05–07) to separate reusable PSP host code from MHP3rd-specific patches.

### Verified License & Clean-Room Boundaries
| Component | Upstream License | Integration Policy |
| --- | --- | --- |
| `include/psprecomp/`, `src/`, `tools/`, `configs/nids.csv` | MIT | Integrate directly with MIT copyright/attribution notices preserved. |
| Generic PSP host/HLE/Vulkan GE code in `profiles/mhp3rd/host/` (after auditing Parts 03, 05, 06, 07) | MIT | Extract reusable PSP logic only; strip all MHP3rd-specific addresses, `DATA.BIN`, and `NPJB-40001` logic. |
| `profiles/mhp3rd/host/adhoc/` | **GPL-3.0-or-later (+ Classpath exception)** | **EXCLUDE** from MIT codebase to prevent license contamination. |
| FFmpeg (`libavcodec`, `libavutil`) | LGPL (external dynamic link) | Do not vendor GPL/LGPL source into MIT files; handle ATRAC3+/media decoding cleanly later. |
| Vendored `third_party/imgui` & `third_party/xxhash` (Parts 12–18) | MIT / BSD-2-Clause | **SKIP** — PW Native already uses Jetpack Compose Material 3 for all Android UI. |

---

## 2. Reusable vs. MHP3rd-Specific Component Mapping

| Yakumo Area | Classification | Target in `MGS-Peace-Walker-Android-Port-` | Status |
| --- | --- | --- | --- |
| `configs/nids.csv` | **Reusable (Generic PSP)** | `/configs/nids.csv` + `tools/psp_analyzer` (`--nids`) | **Integrated (Part 01)** |
| `include/psprecomp/*` (13 framework headers) + `embed_nids.cmake` | **Reusable (Generic PSP)** | `/native/psprecomp/include/psprecomp/*`, `/native/psprecomp/cmake/embed_nids.cmake`, `/native/psp_runtime/psprecomp_bridge.*` | **Integrated (Part 02)** |
| Peace Walker (`ULUS-10509`) TOML Profile Config | **Peace Walker Specific (Clean-Room)** | `/game/peace_walker/profile/peace_walker_ulus10509.toml` (replaces MHP3rd `NPJB-40001`) | **Integrated (Part 02)** |
| `src/*` (`decoder.cpp`, `elf32.cpp`, `guest_memory.cpp`, `interpreter.cpp`, `nid_registry.cpp`, `program_analysis.cpp`, `runtime.cpp`, `deflate.cpp`, `sha256.cpp`) & `tools/*` (`analyzer_main.cpp`, `codegen_main.cpp`, `dump_function.cpp`, `ExportPSPFunctions.java`) | **Reusable (Generic PSP)** | `/native/psprecomp/src/*`, `/tools/psprecomp_tools/*` (`psp_analyze`, `psp_recomp`, `psp_dump_function`), `/game/peace_walker/generated_stub.cpp` | **Integrated (Part 04)** |
| `profiles/mhp3rd/host/audio/*` (`guest_pcm`, `sas_core`, `atrac_decoder`, clean circular `audio_sink`) | **Reusable (Generic PSP)** | `/native/psp_runtime/audio/*` under `namespace pw::audio` (SDL3 & MHP3rd settings stripped for Android AAudio/host pull) | **Integrated (Part 04)** |
| Host build & ISO utilities (`embed_shaders.py`, `extract_iso.py`, `extraction_paths.py`, `wrap_overlay.py`) | **Reusable (Generic PSP)** | `/tools/psprecomp_utils/*` (ready for Vulkan GE SPIR-V embedding & user ISO extraction) | **Integrated (Part 03)** |
| `profiles/mhp3rd/host/gpu/*` (GE state machine, texture decoder, shaders, MMPX, frame interpolation/pacing, descriptor pools, GE-to-Vulkan pipeline/UBO/writeback math) | **Mostly Reusable** | Generic PSP GE state, texture decoder (`RGBA`/`CLUT`/`DXT1-5`/unswizzle), GLSL 450 GE & Android pre-rotation shaders, MMPX, frame interpolation/pacing, dynamic-Vulkan `DescriptorPools`, and `ge_pipeline_state` (UBOs, push constants, blend/depth mapping, sprite expansion, UV clamping, framebuffer writeback) integrated into `native/graphics/ge/` & `native/graphics/vulkan/`; SDL3/ImGui/MHP3rd HUD/glyph/texture-pack/camera_probe/debug/game files excluded | **Integrated (Parts 05–06)** |
| `profiles/mhp3rd/host/hle/*` (Generic PSP HLE core, `ThreadManForUser`, `Kernel_Library`, `SysMemUserForUser`, `ModuleMgrForUser`, `InterruptManager`, `scePower`, `IoFileMgrForUser`, `sceUmdUser`, `sceDisplay`, `sceCtrl`, `sceGe_user`, `sceAudio`, `sceSasCore`, `sceAtrac3plus`, `sceMpeg`, `sceJpegCsc`, `sceUtility*` including `sceUtilitySavedata*`, clean-room `sceLibFont`, `sceDmac`, `sceRtc`, `UtilsForUser`, `sceSuspendForUser`, MIT offline `sceWlanDrv`/`sceNet`) | **Mostly Reusable** | Complete generic PSP HLE suite integrated into `native/psp_runtime/hle/` with USA `ULUS-10509` defaults (`English`, `Cross`, `"BigBoss"`), clean-room MIT `sceLibFont` & offline `sceWlanDrv`/`sceNet`; GPL `hle_adhoc.cpp` and MHP3rd `DATA.BIN`/translation/overlay hooks stripped | **Integrated (Parts 06–07)** |
| `profiles/mhp3rd/host/kernel/*`, `save_data/*`, `movie/*`, `platform/android_*` | **Reusable (Generic PSP)** | Cooperative PSP kernel & ISO9660 reader (`native/psp_runtime/kernel/`), clean-room FIPS-197 AES-128 + PSP Mode 1/3/5 KIRK savedata crypto/storage (`native/psp_runtime/save_data/`), PSMF demuxer & optional AVC decoder (`native/psp_runtime/movie/`), Android API 30+/33+ display-rate & ADPF helpers (`native/platform/`), and Peace Walker `ULUS-10509` host profile (`game/peace_walker/peace_walker_profile.*`) | **Integrated (Part 07)** |
| `profiles/mhp3rd/host/adhoc/*` & `hle/hle_adhoc.cpp` | **GPL-3.0-or-later / MHP3rd Multiplayer** | **Exclude** (replaced by clean-room MIT offline `sceWlanDrv`/`sceNet` stubs) | Excluded (Parts 04 & 06) |
| `profiles/mhp3rd/host/camera/*`, `camera_probe.*`, `debug/*`, `fonts/*`, `game/*`, `gpu/game_hud.*`, `gpu/hud_*`, `gpu/ui_textures.*`, `gpu/texture_pack*`, `gpu/replacement_textures.*`, `gpu/screenshot.*`, `gpu/device_report.*`, `app_paths.*`, `text/translation*`, `ui/*`, `DATA.BIN` / `MWo3` overlays, `NPJB-40001` hooks, desktop/SDL3 packaging | **MHP3rd-Specific / Desktop** | **Exclude** — replaced with clean `game/peace_walker/` (`ULUS-10509`) profile & Jetpack Compose Android app | Excluded |

---

## 3. Current Readiness for Peace Walker (`ULUS-10509`)

**All required Yakumo source parts (Parts 01–07) are now fully integrated.** The repository contains the complete clean-room PSP static recompilation runtime and Peace Walker (`ULUS-10509`) host profile:

- **Static Recompiler & Core (`native/psprecomp/`, `tools/psprecomp_tools/`, `configs/nids.csv`):** Allegrex/VFPU decoder, ELF32/PRX relocator, bounded interpreter fallback, AOT runtime dispatcher, raw DEFLATE, SHA-256, program analyzer, and standalone host `psp_recomp` / `psp_analyze` / `psp_dump_function` tools.
- **Cooperative PSP Kernel & Storage (`native/psp_runtime/kernel/`, `native/psp_runtime/save_data/`, `native/psp_runtime/movie/`):** Deterministic-clock cooperative scheduler, threads/semaphores/event flags/mutexes/callbacks/VTimers, partition allocator, VBlank & GE interrupt delivery, read-only ISO9660 UMD reader, clean-room FIPS-197 AES-128 + PSP Mode 1/3/5 KIRK savedata crypto & `PARAM.SFO` signing, and PSMF movie demuxer.
- **Complete Generic PSP HLE & Audio/GPU (`native/psp_runtime/hle/`, `native/psp_runtime/audio/`, `native/graphics/ge/`, `native/graphics/vulkan/`):** Full HLE coverage (`ThreadManForUser`, `Kernel_Library`, `SysMemUserForUser`, `ModuleMgrForUser`, `InterruptManager`, `scePower`, `IoFileMgrForUser`, `sceUmdUser`, `sceDisplay`, `sceCtrl`, `sceGe_user`, `sceAudio`, `sceSasCore`, `sceAtrac3plus`, `sceMpeg`, `sceLibFont`, `sceUtility*` + `sceUtilitySavedata*`, `sceDmac`, `sceRtc`, `UtilsForUser`), SAS/PCM/ATRAC mixer, and GE state machine / texture decoder / GLSL 450 shaders / dynamic Vulkan descriptor pools.
- **Peace Walker (`ULUS-10509`) Profile & Android Platform (`game/peace_walker/peace_walker_profile.*`, `native/platform/`):** Replaces Monster Hunter Portable 3rd (`NPJB-40001`) with `ULUS-10509` defaults (`English`, `Cross`, `"BigBoss"`) and dynamically loaded Android `ANativeWindow_setFrameRate` + ADPF performance hint sessions.

### Final User-Side Step to Run Your Legal Copy of Peace Walker (`ULUS-10509`)
Because proprietary game executable code is never distributed in this repository, the single remaining step happens locally with your legally obtained `ULUS-10509` UMD ISO:
1. Extract and decrypt `PSP_GAME/SYSDIR/EBOOT.BIN` from your `ULUS-10509` ISO into `EBOOT.ELF`.
2. Build and run the host static recompiler on your decrypted `EBOOT.ELF`:
   `psp_recomp <path/to/EBOOT.ELF> --auto <out_dir>`
3. Rebuild the Android APK passing `-DPW_GENERATED_CORPUS_DIR=<out_dir>` to CMake so `libpw_native.so` links your generated `ULUS-10509` C++ translation units instead of `game/peace_walker/generated_stub.cpp`, then point the app at your `ULUS-10509` ISO.

---

## 4. Upload Status

- **Parts 01–07:** **COMPLETE** — no further Yakumo uploads are needed.
- **Parts 08–18:** **SKIPPED** (MHP3rd-specific UI/translations/tests and vendored desktop Dear ImGui/xxHash, which are replaced by Android Jetpack Compose).



