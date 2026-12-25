/*
 * Copyright (C) 2022 - 2023 askmeaboutloom
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * --------------------------------------------------------------------
 *
 * This code is based on Drawpile, using it under the GNU General Public
 * License, version 3. See 3rdparty/licenses/drawpile/COPYING for details.
 */
#ifndef DPENGINE_PIXELS_H
#define DPENGINE_PIXELS_H
#include <dpcommon/common.h>
#ifndef RUST_BINDGEN
#    include <dpcommon/endianness.h>
#endif


#define DP_BIT15 (1 << 15)

#define DP_TILE_SIZE   64
#define DP_TILE_LENGTH (DP_TILE_SIZE * DP_TILE_SIZE)

// Premultiplied 8 bit pixel
typedef union DP_Pixel8 {
    uint32_t color;
#ifndef RUST_BINDGEN
    struct {
#    if defined(DP_BYTE_ORDER_LITTLE_ENDIAN)
        uint8_t b, g, r, a;
#    elif defined(DP_BYTE_ORDER_BIG_ENDIAN)
        uint8_t a, r, g, b;
#    else
#        error "Unknown byte order"
#    endif
    } DP_ANONYMOUS(bytes);
#endif
} DP_Pixel8;

// Unpremultiplied 8 bit pixel
typedef union DP_UPixel8 {
    uint32_t color;
#ifndef RUST_BINDGEN
    struct {
#    if defined(DP_BYTE_ORDER_LITTLE_ENDIAN)
        uint8_t b, g, r, a;
#    elif defined(DP_BYTE_ORDER_BIG_ENDIAN)
        uint8_t a, r, g, b;
#    else
#        error "Unknown byte order"
#    endif
    } DP_ANONYMOUS(bytes);
#endif
} DP_UPixel8;

// Premultiplied 15 bit pixel
typedef struct DP_Pixel15 {
    uint16_t b, g, r, a;
} DP_Pixel15;

// Premultiplied float pixel
typedef struct DP_PixelFloat {
    float b, g, r, a;
} DP_PixelFloat;

// Unpremultiplied 15 bit pixel
typedef struct DP_UPixel15 {
    uint16_t b, g, r, a;
} DP_UPixel15;

// Unpremultiplied float pixel
typedef struct DP_UPixelFloat {
    float b, g, r, a;
} DP_UPixelFloat;

// Spectral buffer. Only the first 10 floats matter, the rest are for SIMD.
typedef struct DP_Spectral {
    DP_ALIGNAS_SIMD float channels[16];
} DP_Spectral;

typedef struct DP_SplitTile8 {
    uint8_t b[DP_TILE_LENGTH];
    uint8_t g[DP_TILE_LENGTH];
    uint8_t r[DP_TILE_LENGTH];
    uint8_t a[DP_TILE_LENGTH];
} DP_SplitTile8;


uint16_t DP_fix15_mul(uint16_t a, uint16_t b);

uint16_t DP_channel8_to_15(uint8_t c);
uint8_t DP_channel15_to_8(uint16_t c);
float DP_channel8_to_float(uint8_t c);
float DP_channel15_to_float(uint16_t c);
float DP_channel15_to_float_round8(uint16_t c);
uint8_t DP_channel_float_to_8(float c);
uint16_t DP_channel_float_to_15(float c);

DP_Pixel15 DP_pixel8_to_15(DP_Pixel8 pixel);
DP_PixelFloat DP_pixel8_to_float(DP_Pixel8 pixel);
DP_Pixel8 DP_pixel15_to_8(DP_Pixel15 pixel);
DP_Pixel8 DP_pixel_float_to_8(DP_PixelFloat pixel);
DP_UPixel15 DP_upixel8_to_15(DP_UPixel8 pixel);
DP_UPixel8 DP_upixel15_to_8(DP_UPixel15 pixel);
DP_UPixelFloat DP_upixel8_to_float(DP_UPixel8 pixel);
DP_UPixelFloat DP_upixel15_to_float(DP_UPixel15 pixel);
DP_UPixelFloat DP_upixel15_to_float_round8(DP_UPixel15 pixel);
DP_UPixel8 DP_upixel_float_to_8(DP_UPixelFloat pixel);

void DP_pixels8_to_15(DP_Pixel15 *dst, const DP_Pixel8 *src, int count);

// Checks the color channel of each source pixel if it's less than or equal to
// the alpha channel and clamps them if necessary.
void DP_pixels8_to_15_checked(DP_Pixel15 *dst, const DP_Pixel8 *src, int count);

// Clamps the color channels to the alpha channel.
void DP_pixels8_clamp(DP_Pixel8 *pixels, int count);

// Byte-swaps the pixel, clamps the color channels to the alpha channel.
void DP_pixels8_swap_clamp(DP_Pixel8 *pixels, int count);

void DP_pixels15_to_8(DP_Pixel8 *dst, const DP_Pixel15 *src, int count);

void DP_pixels15_to_8_unpremultiply(DP_UPixel8 *dst, const DP_Pixel15 *src,
                                    int count);

// Uses SIMD to convert pixels, but requires high alignments, max_align_t is not
// enough! The pixels of tiles are automatically properly aligned, but e.g. the
// pixels of images or compression buffers are not, so you can't use this there.
void DP_pixels15_to_8_tile(DP_Pixel8 *dst, const DP_Pixel15 *src);

// These transform between 15 bit pixels and split 8 bit channels with each
// channel being delta-encoded. This gives generally better results with zstd
// compression. Credit to Bonbli for suggesting this.
void DP_pixels15_to_split_tile8_delta(DP_SplitTile8 *dst,
                                      const DP_Pixel15 *src);
void DP_split_tile8_delta_to_pixels15(DP_Pixel15 *dst,
                                      const DP_SplitTile8 *src);
void DP_split_tile8_delta_to_pixels15_checked(DP_Pixel15 *dst,
                                              const DP_SplitTile8 *src);

void DP_pixels8_to_split8_delta(uint8_t *DP_RESTRICT dst,
                                const DP_Pixel8 *DP_RESTRICT src, int count);

void DP_split8_delta_to_pixels8(DP_Pixel8 *DP_RESTRICT dst,
                                const uint8_t *DP_RESTRICT src, int count);

void DP_alpha_to_pixels8(DP_Pixel8 *DP_RESTRICT dst,
                         const uint8_t *DP_RESTRICT src, int count);

void DP_alpha_to_pixels8_checked(DP_Pixel8 *DP_RESTRICT dst,
                                 const uint8_t *DP_RESTRICT src, int count);

void DP_alpha_delta_to_pixels8(DP_Pixel8 *DP_RESTRICT dst,
                               const uint8_t *DP_RESTRICT src, int count);

DP_UPixel8 DP_pixel8_unpremultiply(DP_Pixel8 pixel);
DP_UPixel15 DP_pixel15_unpremultiply(DP_Pixel15 pixel);
DP_UPixelFloat DP_pixel_float_unpremultiply(DP_PixelFloat pixel);

DP_Pixel8 DP_pixel8_premultiply(DP_UPixel8 pixel);
DP_Pixel15 DP_pixel15_premultiply(DP_UPixel15 pixel);
DP_PixelFloat DP_pixel_float_premultiply(DP_UPixelFloat pixel);


DP_INLINE DP_Pixel15 DP_pixel15_zero(void)
{
    DP_Pixel15 pixel = {0, 0, 0, 0};
    return pixel;
}

DP_INLINE DP_PixelFloat DP_pixel_float_zero(void)
{
    DP_PixelFloat pixel = {0.0f, 0.0f, 0.0f, 0.0f};
    return pixel;
}

DP_INLINE DP_UPixel15 DP_upixel15_zero(void)
{
    DP_UPixel15 pixel = {0, 0, 0, 0};
    return pixel;
}

DP_INLINE DP_UPixel15 DP_upixel15_from_color(uint32_t color)
{
    DP_UPixel8 pixel = {color};
    return DP_upixel8_to_15(pixel);
}

DP_INLINE DP_UPixelFloat DP_upixel_float_zero(void)
{
    DP_UPixelFloat pixel = {0.0f, 0.0f, 0.0f, 0.0f};
    return pixel;
}

DP_INLINE DP_UPixelFloat DP_upixel_float_from_color(uint32_t color)
{
    DP_UPixel8 pixel = {color};
    return DP_upixel8_to_float(pixel);
}

DP_INLINE bool DP_pixel15_equal(DP_Pixel15 a, DP_Pixel15 b)
{
    return a.b == b.b && a.g == b.g && a.r == b.r && a.a == b.a;
}

DP_INLINE bool DP_upixel15_equal(DP_UPixel15 a, DP_UPixel15 b)
{
    return a.b == b.b && a.g == b.g && a.r == b.r && a.a == b.a;
}


void DP_blend_mask(DP_Pixel15 *dst, DP_UPixel15 src, int blend_mode,
                   const uint16_t *mask, uint16_t opacity, int w, int h,
                   int mask_skip, int base_skip);


void DP_blend_pixels(DP_Pixel15 *DP_RESTRICT dst,
                     const DP_Pixel15 *DP_RESTRICT src, int pixel_count,
                     uint16_t opacity, int blend_mode);

void DP_tint_pixels(DP_Pixel15 *dst, int pixel_count, DP_UPixel8 tint);

void DP_blend_selection(DP_Pixel15 *DP_RESTRICT dst,
                        const DP_Pixel15 *DP_RESTRICT src, int pixel_count,
                        DP_UPixel15 color);

// Needs big SIMD alignment of dst and src, max_align_t is not enough! Only the
// pixels of tiles are properly aligned, really.
void DP_blend_tile(DP_Pixel15 *DP_RESTRICT dst,
                   const DP_Pixel15 *DP_RESTRICT src, uint16_t opacity,
                   int blend_mode);

void DP_mask_tile(DP_Pixel15 *DP_RESTRICT dst,
                  const DP_Pixel15 *DP_RESTRICT src,
                  const DP_Pixel15 *DP_RESTRICT mask);

void DP_mask_tile_in_place(DP_Pixel15 *DP_RESTRICT dst,
                           const DP_Pixel15 *DP_RESTRICT mask);


void DP_posterize_mask(DP_Pixel15 *dst, int posterize_num, const uint16_t *mask,
                       uint16_t opacity, int w, int h, int mask_skip,
                       int base_skip);


// 8 bit pixel Normal blending.

uint8_t DP_pixel8_mul(unsigned int a, unsigned int b);

void DP_blend_color8_to(DP_Pixel8 *DP_RESTRICT out,
                        const DP_Pixel8 *DP_RESTRICT dst, DP_UPixel8 color,
                        int pixel_count, uint8_t opacity);

void DP_blend_color8_background(DP_Pixel8 *DP_RESTRICT dst, DP_UPixel8 color,
                                int pixel_count);

void DP_blend_pixels8(DP_Pixel8 *DP_RESTRICT dst,
                      const DP_Pixel8 *DP_RESTRICT src, int pixel_count,
                      uint8_t opacity);

DP_Pixel8 DP_blend_pixel8(DP_Pixel8 dst, DP_Pixel8 src, uint8_t opacity);

DP_Pixel8 DP_lerp_pixel8(DP_Pixel8 a, DP_Pixel8 b, uint8_t t);


DP_Spectral DP_rgb_to_spectral(float r, float g, float b);

void DP_spectral_to_rgb(const DP_Spectral *spectral, float *out_r, float *out_g,
                        float *out_b);


#endif
