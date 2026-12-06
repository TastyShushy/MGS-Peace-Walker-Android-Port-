#include "psp_runtime/psp_cpu_ops.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pw::runtime {

uint32_t allegrexMin(uint32_t rs, uint32_t rt) {
    const int32_t a = static_cast<int32_t>(rs);
    const int32_t b = static_cast<int32_t>(rt);
    return static_cast<uint32_t>(a < b ? a : b);
}

uint32_t allegrexMax(uint32_t rs, uint32_t rt) {
    const int32_t a = static_cast<int32_t>(rs);
    const int32_t b = static_cast<int32_t>(rt);
    return static_cast<uint32_t>(a > b ? a : b);
}

uint32_t allegrexBitrev(uint32_t rt) {
    uint32_t v = rt;
    v = ((v >> 1) & 0x55555555u) | ((v & 0x55555555u) << 1);
    v = ((v >> 2) & 0x33333333u) | ((v & 0x33333333u) << 2);
    v = ((v >> 4) & 0x0F0F0F0Fu) | ((v & 0x0F0F0F0Fu) << 4);
    v = ((v >> 8) & 0x00FF00FFu) | ((v & 0x00FF00FFu) << 8);
    return (v >> 16) | (v << 16);
}

uint32_t allegrexWsbh(uint32_t rt) {
    return ((rt & 0x00FF00FFu) << 8) | ((rt & 0xFF00FF00u) >> 8);
}

uint32_t allegrexWsbw(uint32_t rt) {
    return ((rt & 0x000000FFu) << 24) |
           ((rt & 0x0000FF00u) << 8) |
           ((rt & 0x00FF0000u) >> 8) |
           ((rt & 0xFF000000u) >> 24);
}

uint32_t allegrexSeb(uint32_t rt) {
    return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(rt & 0xFFu)));
}

uint32_t allegrexSeh(uint32_t rt) {
    return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(rt & 0xFFFFu)));
}

uint32_t allegrexRotr(uint32_t rt, uint32_t sa) {
    const uint32_t shift = sa & 31u;
    if (shift == 0) return rt;
    return (rt >> shift) | (rt << (32u - shift));
}

std::array<float, 4> vfpuVaddQ(const std::array<float, 4>& a, const std::array<float, 4>& b) {
    return {a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3]};
}

float vfpuVdotQ(const std::array<float, 4>& a, const std::array<float, 4>& b) {
    return (a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]) + (a[3] * b[3]);
}

float vfpuVi2f(int32_t value, uint32_t scaleBits) {
    // Allegrex VFPU vi2f multiplies converted float by 2^(-scaleBits)
    const int exp = -static_cast<int>(scaleBits & 31u);
    return std::ldexp(static_cast<float>(value), exp);
}

int32_t vfpuVf2iz(float value, uint32_t scaleBits) {
    // Allegrex VFPU vf2iz multiplies by 2^(scaleBits), truncates toward zero, saturates to int32
    if (std::isnan(value)) {
        return std::numeric_limits<int32_t>::max();
    }
    const double scaled = std::ldexp(static_cast<double>(value), static_cast<int>(scaleBits & 31u));
    if (scaled >= static_cast<double>(std::numeric_limits<int32_t>::max())) {
        return std::numeric_limits<int32_t>::max();
    }
    if (scaled <= static_cast<double>(std::numeric_limits<int32_t>::min())) {
        return std::numeric_limits<int32_t>::min();
    }
    return static_cast<int32_t>(std::trunc(scaled));
}

} // namespace pw::runtime
