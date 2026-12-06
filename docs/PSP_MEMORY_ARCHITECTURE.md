# PSP Memory Architecture & Phase 6B.1 Memory Bus Specification

> **Honest Status Notice:** This document describes the Phase 6B.1 backing memory bus (`PspMemoryBus`) and deterministic partition allocator (`PspPartitionAllocator`). Passing synthetic C++20 unit tests proves memory-bus correctness on synthetic inputs only — it does **NOT** mean *Metal Gear Solid: Peace Walker* (`ULUS-10509`) boots or has been verified.

---

## 1. Verified PSP Hardware Memory Map

Verified against public PSP hardware and firmware technical references:
- **Hitmen — *yet another PlayStationPortable Documentation* (`yapspd`)**
- **TyRaNiD — *The Naked PSP* (user/kernel partition layout)**
- **PSPDEV / PSPSDK (`pspsysmem.h`, `pspgu.h`, linker scripts)**
- **uOFW (Micro Open Firmware clean-room hardware/SysMem documentation)**
- **pspautotests (hardware behavior test corpus for VRAM mirrors & alignment)**

### 1.1 Physical Backing Regions Implemented in Phase 6B.1

| Region | Physical Base | Physical Size | Configurable Hardware Profile Behavior | Phase 6B.1 Status |
| :--- | :--- | :--- | :--- | :--- |
| **Scratchpad SRAM** | `0x00010000` | `16 KiB` (`0x00004000`) | Enabled by default (`profile.enableScratchpad = true`); disabling rejects `0x00010000..0x00013FFF` with `kErrInvalidAddress`. | **Implemented** (synthetic tests) |
| **VRAM (eDRAM)** | `0x04000000` | `2 MiB` (`0x00200000`) | Base bank `0x04000000..0x041FFFFF`. When `profile.enableVramMirrors = true`, linear 4x mirror window `0x04000000..0x047FFFFF` wraps modulo 2 MiB onto the same backing eDRAM. Disabling mirrors restricts access strictly to `0x04000000..0x041FFFFF`. | **Implemented (linear only)** — hardware depth-unswizzle on Mirrors 1 (`0x04200000`) & 3 (`0x04600000`) is **not** implemented yet. |
| **Main RAM (PSP-1000)** | `0x08000000` | `32 MiB` (`0x02000000`) | `PspHardwareProfile::makePsp1000Profile()`: valid `0x08000000..0x09FFFFFF` (8 MiB kernel low + 24 MiB user partition `0x08800000..0x09FFFFFF`). Addresses `>= 0x0A000000` return `kErrInvalidAddress`. | **Implemented** (synthetic tests) |
| **Main RAM (PSP-2000/3000/Go/Street)** | `0x08000000` | `64 MiB` (`0x04000000`) | `PspHardwareProfile::makePsp2000Profile()`: valid `0x08000000..0x0BFFFFFF` (8 MiB kernel low + 56 MiB user/extended partition `0x08800000..0x0BFFFFFF`). Addresses `>= 0x0C000000` return `kErrInvalidAddress`. | **Implemented** (synthetic tests) |

### 1.2 Allegrex Virtual Address Segments (Cached & Uncached Aliases)

The Allegrex CPU uses fixed virtual-to-physical segment decoding via the top 3 address bits (`virtualAddress >> 29`):

| Top 3 Bits | Virtual Window | Allegrex Segment | Cacheability | Physical Mapping | Status in Phase 6B.1 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `000` (`0`) | `0x00000000..0x1FFFFFFF` | `KU0` (User Cached) | Cached | `va & 0x1FFFFFFF` | **Supported** |
| `001` (`1`) | `0x20000000..0x3FFFFFFF` | Unmapped | — | **NONE** | **Explicitly Rejected (`kErrInvalidAddress`)** |
| `010` (`2`) | `0x40000000..0x5FFFFFFF` | `KU1` (User Uncached / Cache-Through) | Uncached | `va & 0x1FFFFFFF` | **Supported** (aliases same backing bytes as `KU0`) |
| `011` (`3`) | `0x60000000..0x7FFFFFFF` | Unmapped | — | **NONE** | **Explicitly Rejected (`kErrInvalidAddress`)** |
| `100` (`4`) | `0x80000000..0x9FFFFFFF` | `KSEG0` (Kernel Cached) | Cached | `va & 0x1FFFFFFF` | **Supported** when `profile.allowKernelSegmentAliases = true` |
| `101` (`5`) | `0xA0000000..0xBFFFFFFF` | `KSEG1` (Kernel Uncached) | Uncached | `va & 0x1FFFFFFF` | **Supported** when `profile.allowKernelSegmentAliases = true` |
| `110` (`6`) | `0xC0000000..0xDFFFFFFF` | `KSEG2` | — | **NONE** | **Explicitly Rejected (`kErrInvalidAddress`)** |
| `111` (`7`) | `0xE0000000..0xFFFFFFFF` | `KSEG3` | — | **NONE** | **Explicitly Rejected (`kErrInvalidAddress`)** |

**Invariant:** Invalid upper segments (`0x20..`, `0x60..`, `0xC0..`, `0xE0..`) are checked **before** masking with `0x1FFFFFFF` and never silently wrap into valid physical RAM, VRAM, or Scratchpad.

### 1.3 Unsupported / Unmapped Regions (Fail-Closed)

All of the following explicitly return `PspStatus::kErrInvalidAddress` (and `nullptr` from `translateToHostPointer`):
- Null page and low vectors (`0x00000000..0x0000FFFF`)
- Unmapped inter-region gaps (`0x00014000..0x03FFFFFF`, `0x04800000..0x07FFFFFF`, `>= 0x0A000000` on PSP-1000, `>= 0x0C000000` on PSP-2000+)
- Hardware MMIO registers (`0x1C000000..0x1FBFFFFF`, e.g., GE/Display/Sysreg/DMAC/KIRK)
- Boot ROM (`0x1FC00000..0x1FFFFFFF`)
- Media Engine private eDRAM bus (not mapped on main Allegrex bus)

---

## 2. Alignment, Endianness & Overflow Rules

- **Endianness:** All multi-byte reads and writes (`readU16`, `writeU16`, `readU32`, `writeU32`) use explicit little-endian byte assembly/disassembly independent of host CPU endianness and without unaligned pointer casts.
- **Validation Precedence:**
  1. Validate mapped base address and overflow-safe range bounds -> `PspStatus::kErrInvalidAddress`.
  2. When `profile.enforceNaturalAlignment == true` (default, matching MIPS32/Allegrex `lh`/`lw`/`sh`/`sw` hardware exceptions):
     - `readU8` / `writeU8`: 1-byte aligned (always aligned).
     - `readU16` / `writeU16`: requires `(guestAddr & 1) == 0`, else `PspStatus::kErrUnalignedAccess`.
     - `readU32` / `writeU32`: requires `(guestAddr & 3) == 0`, else `PspStatus::kErrUnalignedAccess`.
  3. `readBytes` / `writeBytes` accept arbitrary byte alignment and verify bounds via subtraction-only arithmetic so `size_t` / `uint32_t` addition can never overflow or wrap across region/bank boundaries.
- **Zero-Length Spans:** `readBytes`/`writeBytes` with `size == 0` still validate that `guestAddr` is a legal mapped address before returning `kOk`.

---

## 3. Memory Bus & Partition Allocator APIs

- **`IPspMemoryBus`** (`native/psp_runtime/psp_runtime_interface.h`):
  - `readU8`, `readU16`, `readU32`, `writeU8`, `writeU16`, `writeU32`
  - `readBytes(uint32_t guestAddr, std::span<uint8_t>)`
  - `writeBytes(uint32_t guestAddr, std::span<const uint8_t>)`
  - `translateToHostPointer(uint32_t guestAddr, size_t byteLength)` (mutable & const)
- **`PspMemoryBus`** (`native/psp_runtime/psp_memory_bus.h`):
  - Concrete implementation of `IPspMemoryBus` backed by `PspHardwareProfile` (`makePsp1000Profile()` / `makePsp2000Profile()`).
  - Plugs directly into `PspRuntimeContext::memory` while keeping unimplemented kernel/filesystem/VFPU/GE/audio services fail-closed (`UnimplementedPspRuntime`).
- **`PspPartitionAllocator`** (`native/psp_runtime/psp_partition_allocator.h`):
  - Deterministic block allocator managing a validated contiguous range on `PspMemoryBus` (including `createUserRamAllocator(bus)`).
  - Supports `Low`, `High`, and `FixedAddress` placement, power-of-two alignment, zero-on-allocate, sorted free-list coalescing, fragmentation queries (`totalFreeBytes`, `largestFreeBlockBytes`, `freeSegmentCount`), invalid-free detection (`kErrInvalidBlockId`), and double-free detection (`kErrDoubleFree`).
  - **Explicit Scope Boundary:** `PspPartitionAllocator` is a core partition block allocator, **not** a complete `SysMemUserForUser` kernel HLE module (PSP UID management, multi-partition IDs 1..11, SDK version behaviors, and thread locking remain scheduled for Phase 6B.2).

---

## 4. Test Coverage & Remaining Limitations

Covered in `native/tests/test_psp_memory.cpp` (`pw_psp_memory_unit_tests` in CTest and GitHub Actions `native-cpp-unit-tests`):
1. Checked 8/16/32-bit reads & writes + little-endian byte ordering + natural/relaxed alignment modes.
2. Main RAM boundaries on both PSP-1000 (32 MiB) and PSP-2000/3000 (64 MiB) profiles.
3. VRAM 2 MiB bank boundaries, mirror enable/disable toggle, and 16 KiB Scratchpad boundaries & toggle.
4. Cached (`0x00..`, `0x80..`) and uncached (`0x40..`, `0xA0..`) alias consistency + user-only kernel-segment lockout.
5. Explicit rejection of invalid upper segments (`0x28..`, `0x68..`, `0xC8..`, `0xE8..`), null page, MMIO, and boot ROM without silent wraparound.
6. Overflow-safe byte spans (`0xFFFFFFFC`, `SIZE_MAX`, region-end straddles) and cross-region isolation.
7. Partition allocator alignment, `Low`/`High`/`FixedAddress` placement, exhaustion, fragmentation, free coalescing, zero-on-reuse, invalid-free, double-free, and invalid-partition fail-closed behavior.
8. `PspRuntimeContext` integration with fail-closed unimplemented services.

### Remaining Limitations (Deferred to Phase 6B.2+)
- No CPU data-cache coherency simulation (`sceKernelDcacheWritebackInvalidateRange` not yet wired; cached and uncached aliases immediately observe the same backing bytes).
- VRAM Mirrors 1 & 3 hardware depth-buffer unswizzling is not implemented (linear backing only).
- Hardware MMIO registers (`0x1C000000+`) remain unmapped until GE/Display/Sysreg integration.
- No thread-safety mutex around `PspMemoryBus` / `PspPartitionAllocator` yet (Phase 6B.2 adds scheduler & synchronization).
- Not yet tested against a decrypted `ULUS-10509` executable.
