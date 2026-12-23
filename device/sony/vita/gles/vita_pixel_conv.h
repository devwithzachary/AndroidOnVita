#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

static inline uint8_t vita_clamp_u8(int32_t v) {
    if (v < 0) return 0U;
    if (v > 255) return 255U;
    return (uint8_t)v;
}

/*
 * Convert Android HAL_PIXEL_FORMAT_YV12 (Y plane, then V plane, then U plane)
 * into packed 32-bit ABGR8888 memory byte order [R, G, B, 255].
 *
 * Layout matches frameworks/av/media/libstagefright/colorconversion/SoftwareRenderer.cpp:
 *   y_size   = y_stride * h
 *   c_stride = align16(y_stride / 2)
 *   c_size   = c_stride * ((h + 1) / 2)
 *   v_plane  = src + y_size
 *   u_plane  = v_plane + c_size
 */
static inline int vita_conv_yv12_to_abgr8888(const uint8_t* src, size_t src_size,
                                             uint32_t w, uint32_t h,
                                             uint32_t y_stride,
                                             uint8_t* dst, uint32_t dst_stride) {
    if (!src || !dst || w == 0U || h == 0U || y_stride < w || dst_stride < w * 4U) {
        return 0;
    }

    const size_t aligned_h = ((size_t)h + 1U) & ~1U;
    const size_t y_size_aligned = (size_t)y_stride * aligned_h;
    const size_t y_size_exact = (size_t)y_stride * (size_t)h;
    const size_t c_stride = (((size_t)y_stride / 2U) + 15U) & ~15U;
    const size_t c_rows = ((size_t)h + 1U) / 2U;
    const size_t c_size = c_stride * c_rows;

    size_t y_size = y_size_aligned;
    if (y_size + c_size * 2U > src_size) {
        if (y_size_exact + c_size * 2U > src_size) {
            return 0;
        }
        y_size = y_size_exact;
    }

    const uint8_t* y_plane = src;
    const uint8_t* v_plane = src + y_size;
    const uint8_t* u_plane = v_plane + c_size;

    for (uint32_t y = 0U; y < h; ++y) {
        const uint8_t* yrow = y_plane + (size_t)y * y_stride;
        const uint8_t* urow = u_plane + (size_t)(y >> 1) * c_stride;
        const uint8_t* vrow = v_plane + (size_t)(y >> 1) * c_stride;
        uint8_t* drow = dst + (size_t)y * dst_stride;
        uint32_t x = 0U;

#if defined(__ARM_NEON)
        const int16x8_t v_c16 = vdupq_n_s16(16);
        const int16x8_t v_c128 = vdupq_n_s16(128);
        const int16x4_t v_298 = vdup_n_s16(298);
        const int16x4_t v_409 = vdup_n_s16(409);
        const int16x4_t v_100 = vdup_n_s16(100);
        const int16x4_t v_208 = vdup_n_s16(208);
        const int16x4_t v_516 = vdup_n_s16(516);
        const int32x4_t v_round = vdupq_n_s32(128);
        const uint8x8_t v_alpha = vdup_n_u8(255U);

        for (; x + 8U <= w; x += 8U) {
            uint8x8_t y8 = vld1_u8(yrow + x);
            int16x8_t c16 = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(y8)), v_c16);

            /* Load 4 U and 4 V samples and duplicate each horizontally for 4:2:0 */
            uint32_t u4_val = 0U;
            uint32_t v4_val = 0U;
            memcpy(&u4_val, urow + (x >> 1), sizeof(u4_val));
            memcpy(&v4_val, vrow + (x >> 1), sizeof(v4_val));
            uint8x8_t u4_raw = vreinterpret_u8_u32(vdup_n_u32(u4_val));
            uint8x8_t v4_raw = vreinterpret_u8_u32(vdup_n_u32(v4_val));
            uint8x8x2_t u_dup = vzip_u8(u4_raw, u4_raw);
            uint8x8x2_t v_dup = vzip_u8(v4_raw, v4_raw);

            int16x8_t d16 = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(u_dup.val[0])), v_c128);
            int16x8_t e16 = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(v_dup.val[0])), v_c128);

            int16x4_t c_lo = vget_low_s16(c16);
            int16x4_t c_hi = vget_high_s16(c16);
            int16x4_t d_lo = vget_low_s16(d16);
            int16x4_t d_hi = vget_high_s16(d16);
            int16x4_t e_lo = vget_low_s16(e16);
            int16x4_t e_hi = vget_high_s16(e16);

            int32x4_t y_lo = vmlal_s16(v_round, c_lo, v_298);
            int32x4_t y_hi = vmlal_s16(v_round, c_hi, v_298);

            int32x4_t r_lo = vmlal_s16(y_lo, e_lo, v_409);
            int32x4_t r_hi = vmlal_s16(y_hi, e_hi, v_409);

            int32x4_t g_lo = vmlsl_s16(vmlsl_s16(y_lo, d_lo, v_100), e_lo, v_208);
            int32x4_t g_hi = vmlsl_s16(vmlsl_s16(y_hi, d_hi, v_100), e_hi, v_208);

            int32x4_t b_lo = vmlal_s16(y_lo, d_lo, v_516);
            int32x4_t b_hi = vmlal_s16(y_hi, d_hi, v_516);

            uint8x8x4_t rgba;
            rgba.val[0] = vqmovun_s16(vcombine_s16(vshrn_n_s32(r_lo, 8), vshrn_n_s32(r_hi, 8)));
            rgba.val[1] = vqmovun_s16(vcombine_s16(vshrn_n_s32(g_lo, 8), vshrn_n_s32(g_hi, 8)));
            rgba.val[2] = vqmovun_s16(vcombine_s16(vshrn_n_s32(b_lo, 8), vshrn_n_s32(b_hi, 8)));
            rgba.val[3] = v_alpha;
            vst4_u8(drow + x * 4U, rgba);
        }
#endif

        for (; x < w; ++x) {
            const int32_t c = (int32_t)yrow[x] - 16;
            const int32_t d = (int32_t)urow[x >> 1] - 128;
            const int32_t e = (int32_t)vrow[x >> 1] - 128;
            const int32_t y298 = 298 * c + 128;

            drow[x * 4U + 0U] = vita_clamp_u8((y298 + 409 * e) >> 8);
            drow[x * 4U + 1U] = vita_clamp_u8((y298 - 100 * d - 208 * e) >> 8);
            drow[x * 4U + 2U] = vita_clamp_u8((y298 + 516 * d) >> 8);
            drow[x * 4U + 3U] = 255U;
        }
    }

    return 1;
}

/*
 * Expand 16-bit RGB_565 into packed 32-bit ABGR8888 [R, G, B, 255].
 * Avoids the kernel vita_sgx_build_tex_tag() 16-bit half-stride bug.
 */
static inline int vita_conv_rgb565_to_abgr8888(const uint8_t* src, size_t src_size,
                                               uint32_t w, uint32_t h,
                                               uint32_t src_stride_bytes,
                                               uint8_t* dst, uint32_t dst_stride_bytes) {
    if (!src || !dst || w == 0U || h == 0U ||
        src_stride_bytes < w * 2U || dst_stride_bytes < w * 4U) {
        return 0;
    }

    const size_t min_src = (size_t)(h - 1U) * (size_t)src_stride_bytes + (size_t)w * 2U;
    if (src_size < min_src) {
        return 0;
    }

    for (uint32_t y = 0U; y < h; ++y) {
        const uint16_t* srow = (const uint16_t*)(const void*)(src + (size_t)y * src_stride_bytes);
        uint8_t* drow = dst + (size_t)y * dst_stride_bytes;
        for (uint32_t x = 0U; x < w; ++x) {
            const uint16_t p = srow[x];
            uint8_t r = (uint8_t)((p >> 11) & 0x1FU);
            uint8_t g = (uint8_t)((p >> 5) & 0x3FU);
            uint8_t b = (uint8_t)(p & 0x1FU);

            r = (uint8_t)((r << 3) | (r >> 2));
            g = (uint8_t)((g << 2) | (g >> 4));
            b = (uint8_t)((b << 3) | (b >> 2));
            drow[x * 4U + 0U] = r;
            drow[x * 4U + 1U] = g;
            drow[x * 4U + 2U] = b;
            drow[x * 4U + 3U] = 255U;
        }
    }

    return 1;
}

#ifdef __cplusplus
}
#endif
