#!/bin/bash
# Exercise Accelerate's inline NEON wrappers and the SDK's padded matrix columns.
set -euo pipefail
hc=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT; cd "$work"
sdk=$(xcrun --sdk macosx --show-sdk-path)

cat > vectors.m <<'EOF'
#import <Accelerate/Accelerate.h>
#import <simd/simd.h>
#import <simd/matrix_types.h>
#if !defined(SIMD_VECTOR_TYPES) || !defined(SIMD_MATRIX_TYPES_HEADER)
#error expected SDK vector and matrix headers
#endif
_Static_assert(sizeof(vImage_Buffer) == 32, "Accelerate buffer");
_Static_assert(sizeof(matrix_float2x3) == 32, "two columns");
_Static_assert(sizeof(matrix_float3x3) == 48, "three columns");
_Static_assert(sizeof(matrix_float4x3) == 64, "four columns");
_Static_assert(alignof(simd_float3) == 16, "aligned column");
#ifdef __cplusplus
extern "C"
#endif
void compute(const vUInt16 *a, const vUInt16 *b, vUInt16 *out, matrix_float4x3 *m) {
    out[0] = vU16HalfMultiply(*a, *b);
    out[1] = (vUInt16)vS16HalfMultiply((vSInt16)*a, (vSInt16)*b);
    out[2] = (vUInt16)vU64Add((vUInt32)*a, (vUInt32)*b);
    out[3] = (vUInt16)vS64Add((vSInt32)*a, (vSInt32)*b);
    out[4] = (vUInt16)vU64Sub((vUInt32)*a, (vUInt32)*b);
    out[5] = (vUInt16)vS64Sub((vUInt32)*a, (vUInt32)*b);
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 3; ++r)
            m->columns[c][r] += 10*c + r;
}
EOF
cp vectors.m vectors.mm
cat > host.c <<'EOF'
#include <Accelerate/Accelerate.h>
#include <simd/matrix_types.h>
void compute(const vUInt16 *, const vUInt16 *, vUInt16 *, matrix_float4x3 *);
int main(void) {
    vUInt16 a = {65535,65535,65535,65535,3,7,49152,32768};
    vUInt16 b = {65535,32768,4095,257,9,13,65535,16384};
    vUInt16 out[6];
    matrix_float4x3 m = {0};
    m.columns[2][1] = 0.5f;
    compute(&a, &b, out, &m);
    for (int i = 0; i < 8; ++i)
        if (out[0][i] != (uint16_t)((unsigned)a[i] * b[i]) || out[1][i] != out[0][i]) return 1;
    for (int i = 0; i < 2; ++i) {
        uint64_t x = ((uint64x2_t)a)[i], y = ((uint64x2_t)b)[i];
        for (int j = 0; j < 2; ++j) {
            if (((uint64x2_t)out[2+j])[i] != x+y) return 2;
            if (((uint64x2_t)out[4+j])[i] != x-y) return 3;
        }
    }
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 3; ++r)
            if (m.columns[c][r] != 10*c + r + (c == 2 && r == 1 ? 0.5f : 0)) return 4;
    return 0;
}
EOF

# Passing SIMD values by address works. Passing them by value needs a different ABI.
cat > matrix.mm <<'EOF'
#import <simd/matrix_types.h>
extern "C" matrix_float3x3 fetch(const matrix_float3x3 *m) { return *m; }
EOF
cat > neon.mm <<'EOF'
#import <arm_neon.h>
extern "C" uint64x2_t add(uint64x2_t a, uint64x2_t b) { return vaddq_u64(a, b); }
EOF
xcrun clang -isysroot "$sdk" -c host.c -o host.o
for opt in 0 3; do
    flags=(--cache=off -j1 --emit-macho=arm64-macos -isysroot "$sdk" "-O$opt")
    for src in vectors.m vectors.mm; do
        FTLC_VERIFY_IR=1 "$hc" "${flags[@]}" "$src" -o vectors.o
        xcrun clang -isysroot "$sdk" host.o vectors.o -o host
        ./host
    done
    for src in matrix.mm neon.mm; do
        if "$hc" "${flags[@]}" "$src" -o bad.o 2>log; then
            echo "$src -O$opt accepted a by-value SIMD signature" >&2
            exit 1
        fi
        grep -q 'cannot cross a native call' log || { cat log >&2; exit 1; }
    done
done
echo "Objective-C SIMD checks passed"
