#pragma once

#include <array>
#include <cstdint>

namespace pw::runtime {

// Deterministic Allegrex MIPS32r2 + VFPU arithmetic reference primitives.
// Verified against MIPS32r2 / PSP Allegrex specifications and unit-tested on host & CI.
uint32_t allegrexMin(uint32_t rs, uint32_t rt);
uint32_t allegrexMax(uint32_t rs, uint32_t rt);
uint32_t allegrexBitrev(uint32_t rt);
uint32_t allegrexWsbh(uint32_t rt);
uint32_t allegrexWsbw(uint32_t rt);
uint32_t allegrexSeb(uint32_t rt);
uint32_t allegrexSeh(uint32_t rt);
uint32_t allegrexRotr(uint32_t rt, uint32_t sa);

// VFPU quad-vector operations
std::array<float, 4> vfpuVaddQ(const std::array<float, 4>& a, const std::array<float, 4>& b);
float vfpuVdotQ(const std::array<float, 4>& a, const std::array<float, 4>& b);
float vfpuVi2f(int32_t value, uint32_t scaleBits);
int32_t vfpuVf2iz(float value, uint32_t scaleBits);

} // namespace pw::runtime
