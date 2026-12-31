#!/bin/bash
set -euo pipefail
cc=${1:?pass the compiler executable}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/wrap.h" <<'EOF'
#pragma once
#if !__has_include(<arm_neon.h>)
#error expected <arm_neon.h> on aarch64
#endif
#include <arm_neon.h>
EOF

cat > "$tmp/neon_c.c" <<'EOF'
#include "wrap.h"
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

_Static_assert(sizeof(float32x4_t) == 16 && _Alignof(float32x4_t) == 16, "f32x4 layout");
_Static_assert(sizeof(float64x2_t) == 16 && _Alignof(float64x2_t) == 16, "f64x2 layout");
_Static_assert(sizeof(uint32x4_t) == 16 && _Alignof(uint32x4_t) == 16, "u32x4 layout");
_Static_assert(sizeof(uint64x2_t) == 16 && _Alignof(uint64x2_t) == 16, "u64x2 layout");

static uint32_t f32_bits(float x) { uint32_t u = 0; memcpy(&u, &x, 4); return u; }
static uint64_t f64_bits(double x) { uint64_t u = 0; memcpy(&u, &x, 8); return u; }

int main(void) {
    // Unaligned loads/stores across byte offsets 0..7
    unsigned char raw[48] = {0}, dst[48] = {0};
    float32_t sf[4] = {1.5f, -0.0f, (float)NAN, -INFINITY};
    float64_t sd[2] = {-0.0, (double)NAN};
    for (int off = 0; off <= 7; ++off) {
        memcpy(raw + off, sf, 16);
        vst1q_f32((float*)(dst + off), vld1q_f32((const float*)(raw + off)));
        if (memcmp(dst + off, sf, 16) != 0) return 1;
        memcpy(raw + off, sd, 16);
        vst1q_f64((double*)(dst + off), vld1q_f64((const double*)(raw + off)));
        if (memcmp(dst + off, sd, 16) != 0) return 2;
    }

    // vceqq, vandq, vminvq, vreinterpretq
    float a1[4] = {+0.0f, -0.0f, (float)NAN, INFINITY};
    float b1[4] = {-0.0f, +0.0f, (float)NAN, INFINITY};
    uint32_t c1[4];
    vst1q_u32(c1, vceqq_f32(vld1q_f32(a1), vld1q_f32(b1)));
    if (c1[0] != ~0u || c1[1] != ~0u || c1[2] != 0u || c1[3] != ~0u) return 3;

    uint32_t umin[4] = {0x80000000u, 0x7FFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFEu};
    if (vminvq_u32(vld1q_u32(umin)) != 0x7FFFFFFFu) return 4;

    double d1[2] = {+0.0, -0.0};
    double d2[2] = {-0.0, +0.0};
    uint64x2_t dc = vceqq_f64(vld1q_f64(d1), vld1q_f64(d2));
    if (vminvq_u32(vreinterpretq_u32_u64(dc)) != ~0u) return 5;

    uint64_t partial[2] = {0xFFFFFFFF00000000ULL, 0x00000000FFFFFFFFULL};
    uint32_t p32[4];
    vst1q_u32(p32, vreinterpretq_u32_u64(vld1q_u64(partial)));
    if (p32[0] != 0u || p32[1] != ~0u || p32[2] != ~0u || p32[3] != 0u) return 6;
    if (vminvq_u32(vreinterpretq_u32_u64(vld1q_u64(partial))) != 0u) return 7;

    // True fused FMA (cancellation + overflow avoidance + signed zero)
    float fa[4] = {-1.0f, -(1.0f + 0x1p-22f), -FLT_MAX, -0.0f};
    float fb[4] = {1.0f + 0x1p-23f, 1.0f + 0x1p-23f, FLT_MAX, -0.0f};
    float fv[4] = {1.0f - 0x1p-23f, 1.0f + 0x1p-23f, 2.0f, +0.0f};
    float out[4];
    vst1q_f32(out, vfmaq_laneq_f32(vld1q_f32(fa), vld1q_f32(fb), vld1q_f32(fv), 0));
    if (out[0] != -0x1p-46f) return 8;
    vst1q_f32(out, vfmaq_laneq_f32(vld1q_f32(fa), vld1q_f32(fb), vld1q_f32(fv), 1));
    if (out[1] != 0x1p-46f) return 9;
    vst1q_f32(out, vfmaq_laneq_f32(vld1q_f32(fa), vld1q_f32(fb), vld1q_f32(fv), 2));
    if (out[2] != FLT_MAX) return 10;
    vst1q_f32(out, vfmaq_laneq_f32(vld1q_f32(fa), vld1q_f32(fb), vld1q_f32(fv), 3));
    if (f32_bits(out[3]) != 0x80000000u) return 11; // fma(-0.0, +0.0, -0.0) == -0.0

    // The exact product is 16777217, halfway between adjacent floats.
    // Rounding the sum first to double loses the tiny positive addend.
    volatile float x = 24929.0f, y = 673.0f, z = 0x1p-40f;
    fa[0] = z;
    fb[0] = x;
    fv[0] = y;
    vst1q_f32(out, vfmaq_laneq_f32(vld1q_f32(fa), vld1q_f32(fb), vld1q_f32(fv), 0));
    if (out[0] != 16777218.0f) return 20;

    double da[2] = {-1.0, -DBL_MAX};
    double db[2] = {1.0 + 0x1p-52, DBL_MAX};
    double dv[2] = {1.0 - 0x1p-52, 2.0};
    double dout[2];
    vst1q_f64(dout, vfmaq_laneq_f64(vld1q_f64(da), vld1q_f64(db), vld1q_f64(dv), 0));
    if (dout[0] != -0x1p-104) return 12;
    vst1q_f64(dout, vfmaq_laneq_f64(vld1q_f64(da), vld1q_f64(db), vld1q_f64(dv), 1));
    if (dout[1] != DBL_MAX) return 13;

    double dza[2] = {-0.0, +1.0}, dzb[2] = {+0.0, -1.0}, dzv[2] = {+0.0, +1.0};
    vst1q_f64(dout, vfmaq_laneq_f64(vld1q_f64(dza), vld1q_f64(dzb), vld1q_f64(dzv), 0));
    if (f64_bits(dout[0]) != 0x0000000000000000ULL) return 14; // fma(+0, +0, -0) == +0
    vst1q_f64(dout, vfmaq_laneq_f64(vld1q_f64(dza), vld1q_f64(dzb), vld1q_f64(dzv), 1));
    if (f64_bits(dout[1]) != 0x0000000000000000ULL) return 15; // fma(-1, +1, +1) == +0

    return 0;
}
EOF

cat > "$tmp/neon_cxx.cpp" <<'EOF'
#include <cmath>
#include <stdfloat>
#include "wrap.h"
#include <array>
#include <cfloat>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>

static_assert(sizeof(float32x4_t) == 16 && alignof(float32x4_t) == 16);
static_assert(sizeof(float64x2_t) == 16 && alignof(float64x2_t) == 16);
static_assert(sizeof(uint32x4_t) == 16 && alignof(uint32x4_t) == 16);
static_assert(sizeof(uint64x2_t) == 16 && alignof(uint64x2_t) == 16);
static_assert(std::is_trivially_copyable_v<float32x4_t>);
static_assert(std::is_trivially_copyable_v<float64x2_t>);
static_assert(std::is_same_v<std::float32_t, _Float32>);
static_assert(std::is_same_v<std::float64_t, _Float64>);
static_assert(__builtin_ftl_fmaf(24929.0f, 673.0f, 0x1p-40f) == 16777218.0f);

static_assert(noexcept(vld1q_f32(static_cast<const float*>(nullptr))));
static_assert(noexcept(vfmaq_laneq_f64(float64x2_t{}, float64x2_t{}, float64x2_t{}, 1)));

template <int L>
static float32x4_t mul_lane_f32(float32x4_t a, float32x4_t v) noexcept {
    return vmulq_laneq_f32(a, v, L);
}

template <int L>
static float64x2_t fma_lane_f64(float64x2_t a, float64x2_t b, float64x2_t v) noexcept {
    return vfmaq_laneq_f64(a, b, v, L);
}

template <typename T>
static bool mat_eq(const std::array<T, 16>& a, const std::array<T, 16>& b) noexcept {
    if constexpr (std::is_same_v<T, float>) {
        uint32x4_t c0 = vceqq_f32(vld1q_f32(a.data() + 0), vld1q_f32(b.data() + 0));
        uint32x4_t c1 = vceqq_f32(vld1q_f32(a.data() + 4), vld1q_f32(b.data() + 4));
        uint32x4_t c2 = vceqq_f32(vld1q_f32(a.data() + 8), vld1q_f32(b.data() + 8));
        uint32x4_t c3 = vceqq_f32(vld1q_f32(a.data() + 12), vld1q_f32(b.data() + 12));
        uint32x4_t all = vandq_u32(vandq_u32(c0, c1), vandq_u32(c2, c3));
        return vminvq_u32(all) != 0;
    } else {
        uint64x2_t acc = vceqq_f64(vld1q_f64(a.data()), vld1q_f64(b.data()));
        for (size_t i = 2; i < 16; i += 2) {
            acc = vandq_u64(acc, vceqq_f64(vld1q_f64(a.data() + i), vld1q_f64(b.data() + i)));
        }
        return vminvq_u32(vreinterpretq_u32_u64(acc)) != 0;
    }
}

template <typename T>
static void mat_mul(const std::array<T, 16>& lhs, const std::array<T, 16>& rhs, std::array<T, 16>& out) noexcept {
    if constexpr (std::is_same_v<T, float>) {
        const float32x4_t c0 = vld1q_f32(lhs.data() + 0);
        const float32x4_t c1 = vld1q_f32(lhs.data() + 4);
        const float32x4_t c2 = vld1q_f32(lhs.data() + 8);
        const float32x4_t c3 = vld1q_f32(lhs.data() + 12);
        for (size_t col = 0; col < 16; col += 4) {
            const float32x4_t r = vld1q_f32(rhs.data() + col);
            float32x4_t res = vmulq_laneq_f32(c0, r, 0);
            res = vfmaq_laneq_f32(res, c1, r, 1);
            res = vfmaq_laneq_f32(res, c2, r, 2);
            res = vfmaq_laneq_f32(res, c3, r, 3);
            vst1q_f32(out.data() + col, res);
        }
    } else {
        const float64x2_t c0Lo = vld1q_f64(lhs.data() + 0), c0Hi = vld1q_f64(lhs.data() + 2);
        const float64x2_t c1Lo = vld1q_f64(lhs.data() + 4), c1Hi = vld1q_f64(lhs.data() + 6);
        const float64x2_t c2Lo = vld1q_f64(lhs.data() + 8), c2Hi = vld1q_f64(lhs.data() + 10);
        const float64x2_t c3Lo = vld1q_f64(lhs.data() + 12), c3Hi = vld1q_f64(lhs.data() + 14);
        for (size_t col = 0; col < 16; col += 4) {
            const float64x2_t rLo = vld1q_f64(rhs.data() + col);
            const float64x2_t rHi = vld1q_f64(rhs.data() + col + 2);
            float64x2_t resLo = vmulq_laneq_f64(c0Lo, rLo, 0);
            resLo = vfmaq_laneq_f64(resLo, c1Lo, rLo, 1);
            resLo = vfmaq_laneq_f64(resLo, c2Lo, rHi, 0);
            resLo = vfmaq_laneq_f64(resLo, c3Lo, rHi, 1);
            float64x2_t resHi = vmulq_laneq_f64(c0Hi, rLo, 0);
            resHi = vfmaq_laneq_f64(resHi, c1Hi, rLo, 1);
            resHi = vfmaq_laneq_f64(resHi, c2Hi, rHi, 0);
            resHi = vfmaq_laneq_f64(resHi, c3Hi, rHi, 1);
            vst1q_f64(out.data() + col, resLo);
            vst1q_f64(out.data() + col + 2, resHi);
        }
    }
}

int main() {
    // Template + constexpr + enum lane indices
    constexpr int lane2 = 2;
    enum { Lane1 = 1 };
    float fa[4] = {2.0f, -3.0f, 4.0f, 5.0f};
    float fv[4] = {10.0f, 20.0f, 30.0f, std::numeric_limits<float>::quiet_NaN()};
    float fo[4];
    vst1q_f32(fo, mul_lane_f32<lane2>(vld1q_f32(fa), vld1q_f32(fv)));
    if (fo[0] != 60.0f || fo[1] != -90.0f || fo[2] != 120.0f || fo[3] != 150.0f) return 1;

    double da[2] = {-1.0, 2.0}, db[2] = {1.0 + 0x1p-52, 3.0}, dv[2] = {std::numeric_limits<double>::quiet_NaN(), 1.0 - 0x1p-52};
    double do2[2];
    vst1q_f64(do2, fma_lane_f64<Lane1>(vld1q_f64(da), vld1q_f64(db), vld1q_f64(dv)));
    if (do2[0] != -0x1p-104) return 2;

    // 4x4 float and double matrix eq + mul (signed zero, NaN, FMA)
    std::array<float, 16> af{}, bf{}, outf{};
    std::array<double, 16> ad{}, bd{}, outd{};
    for (size_t i = 0; i < 16; ++i) {
        af[i] = bf[i] = (i % 5 == 0) ? 1.0f : 0.0f;
        ad[i] = bd[i] = (i % 5 == 0) ? 1.0 : 0.0;
    }
    bf[4] = -0.0f;
    bd[4] = -0.0;
    if (!mat_eq(af, bf) || !mat_eq(ad, bd)) return 3;
    af[7] = bf[7] = std::numeric_limits<float>::quiet_NaN();
    ad[7] = bd[7] = std::numeric_limits<double>::quiet_NaN();
    if (mat_eq(af, bf) || mat_eq(ad, bd)) return 4;

    std::array<float, 16> lf{
        -1.0f, 0, 0, -FLT_MAX,
        1.0f + 0x1p-23f, 1, 0, FLT_MAX,
        0, 0, 1, 0,
        0, 0, 0, 1};
    std::array<float, 16> rf{
        1.0f, 1.0f - 0x1p-23f, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        1.0f, 2.0f, 0, 0};
    mat_mul(lf, rf, outf);
    if (outf[0] != -0x1p-46f || outf[15] != FLT_MAX) return 5;

    std::array<double, 16> ld{
        -1.0, 0, 0, -DBL_MAX,
        1.0 + 0x1p-52, 1, 0, DBL_MAX,
        0, 0, 1, 0,
        0, 0, 0, 1};
    std::array<double, 16> rd{
        1.0, 1.0 - 0x1p-52, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        1.0, 2.0, 0, 0};
    mat_mul(ld, rd, outd);
    if (outd[0] != -0x1p-104 || outd[15] != DBL_MAX) return 6;

    return 0;
}
EOF

# User code without <arm_neon.h> is unaffected by NEON lane checks
cat > "$tmp/no_neon.cpp" <<'EOF'
int vmulq_laneq_f32(int a, int b, int c) { return a + b + c; }
int main() {
    int k = 99;
    return vmulq_laneq_f32(1, 2, k) != 102;
}
EOF

for level in 0 3; do
    "$cc" --cache=off -std=c23 "-O$level" "$tmp/neon_c.c" -o "$tmp/neon_c_$level"
    "$tmp/neon_c_$level"
    "$cc" --cache=off -std=c++23 "-O$level" "$tmp/neon_cxx.cpp" -o "$tmp/neon_cxx_$level"
    "$tmp/neon_cxx_$level"
    "$cc" --cache=off -std=c++23 "-O$level" "$tmp/no_neon.cpp" -o "$tmp/no_neon_$level"
    "$tmp/no_neon_$level"
done

# Negative compile-time lane bounds & constant checks (C and C++)
reject_case() {
    local lang=$1 ext=$2 body=$3 pattern=$4
    cat > "$tmp/bad.$ext" <<EOF
#include <arm_neon.h>
$body
EOF
    if "$cc" --cache=off -std="$lang" -fsyntax-only "$tmp/bad.$ext" > "$tmp/err.log" 2>&1; then
        echo "expected compile failure for: $body ($lang)" >&2
        exit 1
    fi
    grep -qE "$pattern" "$tmp/err.log" || {
        echo "unexpected diagnostic for: $body ($lang)" >&2
        cat "$tmp/err.log" >&2
        exit 1
    }
}

reject_case c23 c 'float32x4_t f(float32x4_t a, float32x4_t v) { return vmulq_laneq_f32(a, v, -1); }' 'out of range'
reject_case c23 c 'float32x4_t f(float32x4_t a, float32x4_t v) { return vmulq_laneq_f32(a, v, 4); }' 'out of range'
reject_case c23 c 'float64x2_t f(float64x2_t a, float64x2_t v) { return vmulq_laneq_f64(a, v, -1); }' 'out of range'
reject_case c23 c 'float64x2_t f(float64x2_t a, float64x2_t v) { return vmulq_laneq_f64(a, v, 2); }' 'out of range'
reject_case c23 c 'float32x4_t f(float32x4_t a, float32x4_t b, float32x4_t v) { return vfmaq_laneq_f32(a, b, v, 4); }' 'out of range'
reject_case c23 c 'float64x2_t f(float64x2_t a, float64x2_t b, float64x2_t v) { return vfmaq_laneq_f64(a, b, v, 2); }' 'out of range'
reject_case c23 c 'float32x4_t f(float32x4_t a, float32x4_t v) { return vmulq_laneq_f32(a, v, 0x100000000LL); }' 'out of range'
reject_case c23 c 'float32x4_t f(float32x4_t a, float32x4_t v, int k) { return vmulq_laneq_f32(a, v, k); }' 'not an integer constant'
reject_case c23 c 'float32x4_t f(float32x4_t a, float32x4_t v) { return vmulq_laneq_f32(a, v, 1.0); }' 'integer constant'

reject_case c++23 cpp 'float32x4_t f(float32x4_t a, float32x4_t v) { return vmulq_laneq_f32(a, v, 4); }' 'out of range'
reject_case c++23 cpp 'float64x2_t f(float64x2_t a, float64x2_t b, float64x2_t v) { return vfmaq_laneq_f64(a, b, v, -1); }' 'out of range'
reject_case c++23 cpp 'float32x4_t f(float32x4_t a, float32x4_t v, int k) { return vmulq_laneq_f32(a, v, k); }' 'not an integer constant'
reject_case c++23 cpp 'float32x4_t f(float32x4_t a, float32x4_t v) { return vmulq_laneq_f32(a, v, 0x100000000LL); }' 'out of range'
reject_case c++23 cpp 'float32x4_t f(float32x4_t a, float32x4_t v) { return vmulq_laneq_f32(a, v, 1.5); }' 'integer constant'
reject_case c++23 cpp 'enum class E { Z = 0 }; float32x4_t f(float32x4_t a, float32x4_t v) { return vmulq_laneq_f32(a, v, E::Z); }' 'integer constant'
reject_case c++23 cpp 'template <int L> float32x4_t g(float32x4_t a, float32x4_t v) { return vmulq_laneq_f32(a, v, L); } float32x4_t f(float32x4_t a, float32x4_t v) { return g<4>(a, v); }' 'out of range'

# Freestanding Mach-O C++ module check on Apple silicon (no runtime FMA helpers)
if [[ $(uname -s) == Darwin ]]; then
    cat > "$tmp/macho_neon.cpp" <<'EOF'
#include <arm_neon.h>
extern "C" __attribute__((export_name("neon_fma_f32")))
void neon_fma_f32(const float* a, const float* b, const float* v, float* out) noexcept {
    vst1q_f32(out, vfmaq_laneq_f32(vld1q_f32(a), vld1q_f32(b), vld1q_f32(v), 1));
}
extern "C" __attribute__((export_name("neon_fma_f64")))
void neon_fma_f64(const double* a, const double* b, const double* v, double* out) noexcept {
    vst1q_f64(out, vfmaq_laneq_f64(vld1q_f64(a), vld1q_f64(b), vld1q_f64(v), 1));
}
EOF
    cat > "$tmp/macho_host.c" <<'EOF'
#include <float.h>
extern void neon_fma_f32(const float* a, const float* b, const float* v, float* out);
extern void neon_fma_f64(const double* a, const double* b, const double* v, double* out);
int main(void) {
    float a[4] = {-1.0f, -FLT_MAX, 0.0f, 1.0f};
    float b[4] = {1.0f + 0x1p-23f, FLT_MAX, 2.0f, 3.0f};
    float v[4] = {0.0f, 1.0f - 0x1p-23f, 0.0f, 0.0f};
    float fo[4] = {0};
    neon_fma_f32(a, b, v, fo);
    if (fo[0] != -0x1p-46f) return 1;
    double da[2] = {-1.0, -DBL_MAX};
    double db[2] = {1.0 + 0x1p-52, DBL_MAX};
    double dv[2] = {0.0, 1.0 - 0x1p-52};
    double d_out[2] = {0};
    neon_fma_f64(da, db, dv, d_out);
    if (d_out[0] != -0x1p-104) return 2;
    return 0;
}
EOF
    xcrun clang -arch arm64 -c "$tmp/macho_host.c" -o "$tmp/macho_host.o"
    for level in 0 3; do
        "$cc" --cache=off --emit-macho=arm64-macos --macho-cxx "-O$level" "$tmp/macho_neon.cpp" -o "$tmp/macho_neon_$level.o"
        xcrun clang -arch arm64 "$tmp/macho_host.o" "$tmp/macho_neon_$level.o" -o "$tmp/macho_run_$level"
        "$tmp/macho_run_$level"
    done
fi

echo 'ARM NEON checks passed'
