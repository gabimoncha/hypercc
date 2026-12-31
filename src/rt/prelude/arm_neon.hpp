// MIT License, see LICENSE
// Copyright (c) 2026 Rysana, Inc.

//@section-c arm_neon.h
#if defined(__aarch64__)
#ifdef __cplusplus
#define __FTL_NEON_FN __attribute__((always_inline)) inline
#define __FTL_NEON_NOEXCEPT noexcept
#else
#define __FTL_NEON_FN __attribute__((always_inline)) inline
#define __FTL_NEON_NOEXCEPT
typedef float float32_t;
typedef double float64_t;
#endif
typedef struct __ftl_neon_f32x4 { _Alignas(16) float __ftl_v[4]; } float32x4_t;
typedef struct __ftl_neon_f64x2 { _Alignas(16) double __ftl_v[2]; } float64x2_t;
typedef struct __ftl_neon_u32x4 { _Alignas(16) uint32_t __ftl_v[4]; } uint32x4_t;
// Use the vector_size representation so SDK vectors can be reinterpreted
// without changing their bits, even when the lane counts differ.
typedef __ftl_gvec_size(16) uint16_t uint16x8_t;
typedef __ftl_gvec_size(16) int16_t int16x8_t;
typedef __ftl_gvec_size(16) uint64_t uint64x2_t;
typedef __ftl_gvec_size(16) int64_t int64x2_t;

// Signed and unsigned NEON arithmetic keep the same low bits on overflow.
__FTL_NEON_FN uint16x8_t vmulq_u16(uint16x8_t a, uint16x8_t b) __FTL_NEON_NOEXCEPT {
  return a * b;
}
__FTL_NEON_FN int16x8_t vmulq_s16(int16x8_t a, int16x8_t b) __FTL_NEON_NOEXCEPT {
  return (int16x8_t)vmulq_u16((uint16x8_t)a, (uint16x8_t)b);
}
__FTL_NEON_FN uint64x2_t vaddq_u64(uint64x2_t a, uint64x2_t b) __FTL_NEON_NOEXCEPT {
  return a + b;
}
__FTL_NEON_FN int64x2_t vaddq_s64(int64x2_t a, int64x2_t b) __FTL_NEON_NOEXCEPT {
  return (int64x2_t)vaddq_u64((uint64x2_t)a, (uint64x2_t)b);
}
__FTL_NEON_FN uint64x2_t vsubq_u64(uint64x2_t a, uint64x2_t b) __FTL_NEON_NOEXCEPT {
  return a - b;
}
__FTL_NEON_FN int64x2_t vsubq_s64(int64x2_t a, int64x2_t b) __FTL_NEON_NOEXCEPT {
  return (int64x2_t)vsubq_u64((uint64x2_t)a, (uint64x2_t)b);
}

__FTL_NEON_FN float32x4_t vld1q_f32(const float* p) __FTL_NEON_NOEXCEPT {
  float32x4_t r;
  __builtin_memcpy(&r, p, 16);
  return r;
}
__FTL_NEON_FN float64x2_t vld1q_f64(const double* p) __FTL_NEON_NOEXCEPT {
  float64x2_t r;
  __builtin_memcpy(&r, p, 16);
  return r;
}
__FTL_NEON_FN uint32x4_t vld1q_u32(const uint32_t* p) __FTL_NEON_NOEXCEPT {
  uint32x4_t r;
  __builtin_memcpy(&r, p, 16);
  return r;
}
__FTL_NEON_FN uint64x2_t vld1q_u64(const uint64_t* p) __FTL_NEON_NOEXCEPT {
  uint64x2_t r;
  __builtin_memcpy(&r, p, 16);
  return r;
}
__FTL_NEON_FN void vst1q_f32(float* p, float32x4_t a) __FTL_NEON_NOEXCEPT {
  __builtin_memcpy(p, &a, 16);
}
__FTL_NEON_FN void vst1q_f64(double* p, float64x2_t a) __FTL_NEON_NOEXCEPT {
  __builtin_memcpy(p, &a, 16);
}
__FTL_NEON_FN void vst1q_u32(uint32_t* p, uint32x4_t a) __FTL_NEON_NOEXCEPT {
  __builtin_memcpy(p, &a, 16);
}
__FTL_NEON_FN void vst1q_u64(uint64_t* p, uint64x2_t a) __FTL_NEON_NOEXCEPT {
  __builtin_memcpy(p, &a, 16);
}
__FTL_NEON_FN uint32x4_t vceqq_f32(float32x4_t a, float32x4_t b) __FTL_NEON_NOEXCEPT {
  uint32x4_t r;
  r.__ftl_v[0] = a.__ftl_v[0] == b.__ftl_v[0] ? ~(uint32_t)0 : (uint32_t)0;
  r.__ftl_v[1] = a.__ftl_v[1] == b.__ftl_v[1] ? ~(uint32_t)0 : (uint32_t)0;
  r.__ftl_v[2] = a.__ftl_v[2] == b.__ftl_v[2] ? ~(uint32_t)0 : (uint32_t)0;
  r.__ftl_v[3] = a.__ftl_v[3] == b.__ftl_v[3] ? ~(uint32_t)0 : (uint32_t)0;
  return r;
}
__FTL_NEON_FN uint64x2_t vceqq_f64(float64x2_t a, float64x2_t b) __FTL_NEON_NOEXCEPT {
  uint64x2_t r;
  r[0] = a.__ftl_v[0] == b.__ftl_v[0] ? ~(uint64_t)0 : (uint64_t)0;
  r[1] = a.__ftl_v[1] == b.__ftl_v[1] ? ~(uint64_t)0 : (uint64_t)0;
  return r;
}
__FTL_NEON_FN uint32x4_t vceqq_u32(uint32x4_t a, uint32x4_t b) __FTL_NEON_NOEXCEPT {
  uint32x4_t r;
  r.__ftl_v[0] = a.__ftl_v[0] == b.__ftl_v[0] ? ~(uint32_t)0 : (uint32_t)0;
  r.__ftl_v[1] = a.__ftl_v[1] == b.__ftl_v[1] ? ~(uint32_t)0 : (uint32_t)0;
  r.__ftl_v[2] = a.__ftl_v[2] == b.__ftl_v[2] ? ~(uint32_t)0 : (uint32_t)0;
  r.__ftl_v[3] = a.__ftl_v[3] == b.__ftl_v[3] ? ~(uint32_t)0 : (uint32_t)0;
  return r;
}
__FTL_NEON_FN uint64x2_t vceqq_u64(uint64x2_t a, uint64x2_t b) __FTL_NEON_NOEXCEPT {
  uint64x2_t r;
  r[0] = a[0] == b[0] ? ~(uint64_t)0 : (uint64_t)0;
  r[1] = a[1] == b[1] ? ~(uint64_t)0 : (uint64_t)0;
  return r;
}
__FTL_NEON_FN uint32x4_t vandq_u32(uint32x4_t a, uint32x4_t b) __FTL_NEON_NOEXCEPT {
  uint32x4_t r;
  r.__ftl_v[0] = a.__ftl_v[0] & b.__ftl_v[0];
  r.__ftl_v[1] = a.__ftl_v[1] & b.__ftl_v[1];
  r.__ftl_v[2] = a.__ftl_v[2] & b.__ftl_v[2];
  r.__ftl_v[3] = a.__ftl_v[3] & b.__ftl_v[3];
  return r;
}
__FTL_NEON_FN uint64x2_t vandq_u64(uint64x2_t a, uint64x2_t b) __FTL_NEON_NOEXCEPT {
  return a & b;
}
__FTL_NEON_FN uint32_t vminvq_u32(uint32x4_t a) __FTL_NEON_NOEXCEPT {
  uint32_t m0 = a.__ftl_v[0] < a.__ftl_v[1] ? a.__ftl_v[0] : a.__ftl_v[1];
  uint32_t m1 = a.__ftl_v[2] < a.__ftl_v[3] ? a.__ftl_v[2] : a.__ftl_v[3];
  return m0 < m1 ? m0 : m1;
}
__FTL_NEON_FN uint32x4_t vreinterpretq_u32_u64(uint64x2_t a) __FTL_NEON_NOEXCEPT {
  uint32x4_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN uint64x2_t vreinterpretq_u64_u32(uint32x4_t a) __FTL_NEON_NOEXCEPT {
  uint64x2_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN uint32x4_t vreinterpretq_u32_f32(float32x4_t a) __FTL_NEON_NOEXCEPT {
  uint32x4_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN float32x4_t vreinterpretq_f32_u32(uint32x4_t a) __FTL_NEON_NOEXCEPT {
  float32x4_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN uint64x2_t vreinterpretq_u64_f64(float64x2_t a) __FTL_NEON_NOEXCEPT {
  uint64x2_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN float64x2_t vreinterpretq_f64_u64(uint64x2_t a) __FTL_NEON_NOEXCEPT {
  float64x2_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN float32x4_t vreinterpretq_f32_f64(float64x2_t a) __FTL_NEON_NOEXCEPT {
  float32x4_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN float64x2_t vreinterpretq_f64_f32(float32x4_t a) __FTL_NEON_NOEXCEPT {
  float64x2_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN float32x4_t vreinterpretq_f32_u64(uint64x2_t a) __FTL_NEON_NOEXCEPT {
  float32x4_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN uint64x2_t vreinterpretq_u64_f32(float32x4_t a) __FTL_NEON_NOEXCEPT {
  uint64x2_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN float64x2_t vreinterpretq_f64_u32(uint32x4_t a) __FTL_NEON_NOEXCEPT {
  float64x2_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN uint32x4_t vreinterpretq_u32_f64(float64x2_t a) __FTL_NEON_NOEXCEPT {
  uint32x4_t r;
  __builtin_memcpy(&r, &a, 16);
  return r;
}
__FTL_NEON_FN float32x4_t vmulq_laneq_f32(float32x4_t a, float32x4_t v, const int lane) __FTL_NEON_NOEXCEPT {
  float32x4_t r;
  float s = v.__ftl_v[lane & 3];
  r.__ftl_v[0] = a.__ftl_v[0] * s;
  r.__ftl_v[1] = a.__ftl_v[1] * s;
  r.__ftl_v[2] = a.__ftl_v[2] * s;
  r.__ftl_v[3] = a.__ftl_v[3] * s;
  return r;
}
__FTL_NEON_FN float64x2_t vmulq_laneq_f64(float64x2_t a, float64x2_t v, const int lane) __FTL_NEON_NOEXCEPT {
  float64x2_t r;
  double s = v.__ftl_v[lane & 1];
  r.__ftl_v[0] = a.__ftl_v[0] * s;
  r.__ftl_v[1] = a.__ftl_v[1] * s;
  return r;
}
__FTL_NEON_FN float32x4_t vfmaq_laneq_f32(float32x4_t a, float32x4_t b, float32x4_t v, const int lane) __FTL_NEON_NOEXCEPT {
  float32x4_t r;
  float s = v.__ftl_v[lane & 3];
  r.__ftl_v[0] = __builtin_ftl_fmaf(b.__ftl_v[0], s, a.__ftl_v[0]);
  r.__ftl_v[1] = __builtin_ftl_fmaf(b.__ftl_v[1], s, a.__ftl_v[1]);
  r.__ftl_v[2] = __builtin_ftl_fmaf(b.__ftl_v[2], s, a.__ftl_v[2]);
  r.__ftl_v[3] = __builtin_ftl_fmaf(b.__ftl_v[3], s, a.__ftl_v[3]);
  return r;
}
__FTL_NEON_FN float64x2_t vfmaq_laneq_f64(float64x2_t a, float64x2_t b, float64x2_t v, const int lane) __FTL_NEON_NOEXCEPT {
  float64x2_t r;
  double s = v.__ftl_v[lane & 1];
  r.__ftl_v[0] = __builtin_ftl_fma(b.__ftl_v[0], s, a.__ftl_v[0]);
  r.__ftl_v[1] = __builtin_ftl_fma(b.__ftl_v[1], s, a.__ftl_v[1]);
  return r;
}
#undef __FTL_NEON_FN
#undef __FTL_NEON_NOEXCEPT
#endif
