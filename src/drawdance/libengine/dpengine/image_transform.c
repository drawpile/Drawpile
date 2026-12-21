/*
 * Copyright (C) 2022-2023 askmeaboutloom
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
 * If not otherwise noted, this code is wholly based on the Qt framework's
 * raster paint engine implementation, using it under the GNU General Public
 * License, version 3. See 3rdparty/licenses/qt/license.GPL3 for details.
 */
#include "image_transform.h"
#include "dpcommon/conversions.h"
#include "draw_context.h"
#include "image.h"
#include "pixels.h"
#include <dpcommon/common.h>
#include <dpcommon/geom.h>
#include <dpmsg/blend_mode.h>
#include <dpmsg/messages.h>
#include <qgrayraster_inc.h>
#include <helpers.h> // CLAMP


struct DP_RenderSpansData {
    int src_width, src_height;
    const DP_Pixel8 *src_pixels;
    int dst_width, dst_height;
    DP_Pixel8 *dst_pixels;
    DP_Transform tf;
    DP_ImageTransformOptions opts;
    DP_Pixel8 *buffer;
};


static DP_Pixel8 get_pixel_blank(int width, int height, const DP_Pixel8 *pixels,
                                 int x, int y)
{
    if (x >= 0 && x < width && y >= 0 && y < height) {
        return pixels[y * width + x];
    }
    else {
        return (DP_Pixel8){0};
    }
}

static DP_Pixel8 get_pixel_clamp(int width, int height, const DP_Pixel8 *pixels,
                                 int x, int y)
{
    return pixels[DP_clamp_int(y, 0, height - 1) * width
                  + DP_clamp_int(x, 0, width - 1)];
}

static uint32_t fetch_transformed_pixel_nearest(
    int width, int height, const DP_Pixel8 *pixels, double px, double py,
    DP_Pixel8 (*get_pixel)(int, int, const DP_Pixel8 *, int, int))
{
    int x = DP_double_to_int(px + 0.5);
    int y = DP_double_to_int(py + 0.5);
    return get_pixel(width, height, pixels, x, y).color;
}

static uint32_t interpolate_pixel(uint32_t x, uint32_t a, uint32_t y,
                                  uint32_t b)
{
    uint32_t t = (x & 0xff00ff) * a + (y & 0xff00ff) * b;
    t >>= 8;
    t &= 0xff00ff;
    x = ((x >> 8) & 0xff00ff) * a + ((y >> 8) & 0xff00ff) * b;
    x &= 0xff00ff00;
    x |= t;
    return x;
}

static uint32_t interpolate_4_pixels(uint32_t tl, uint32_t tr, uint32_t bl,
                                     uint32_t br, uint32_t distx,
                                     uint32_t disty)
{
    uint32_t idistx = 256 - distx;
    uint32_t idisty = 256 - disty;
    uint32_t xtop = interpolate_pixel(tl, idistx, tr, distx);
    uint32_t xbot = interpolate_pixel(bl, idistx, br, distx);
    return interpolate_pixel(xtop, idisty, xbot, disty);
}

static void get_bilinear_params(
    int width, int height, const DP_Pixel8 *pixels, double px, double py,
    int *out_x1, int *out_y1, DP_Pixel8 *out_tl, DP_Pixel8 *out_tr,
    DP_Pixel8 *out_bl, DP_Pixel8 *out_br,
    DP_Pixel8 (*get_pixel)(int, int, const DP_Pixel8 *, int, int))
{
    int x1 = DP_double_to_int(px) - (px < 0 ? 1 : 0);
    int y1 = DP_double_to_int(py) - (py < 0 ? 1 : 0);
    int x2 = x1 + 1;
    int y2 = y1 + 1;
    *out_x1 = x1;
    *out_y1 = y1;
    *out_tl = get_pixel(width, height, pixels, x1, y1);
    *out_tr = get_pixel(width, height, pixels, x2, y1);
    *out_bl = get_pixel(width, height, pixels, x1, y2);
    *out_br = get_pixel(width, height, pixels, x2, y2);
}

static uint32_t fetch_transformed_pixel_bilinear(
    int width, int height, const DP_Pixel8 *pixels, double px, double py,
    DP_Pixel8 (*get_pixel)(int, int, const DP_Pixel8 *, int, int))
{
    int x1, y1;
    DP_Pixel8 tl, tr, bl, br;
    get_bilinear_params(width, height, pixels, px, py, &x1, &y1, &tl, &tr, &bl,
                        &br, get_pixel);

    uint32_t distx = DP_double_to_uint32((px - DP_int_to_double(x1)) * 256.0);
    uint32_t disty = DP_double_to_uint32((py - DP_int_to_double(y1)) * 256.0);

    return interpolate_4_pixels(tl.color, tr.color, bl.color, br.color, distx,
                                disty);
}

static float lerpf(float a, float b, float t)
{
    return a + t * (b - a);
}

DP_ImageTransformOptionsBinary DP_image_transform_options_binary_default(void)
{
    return (DP_ImageTransformOptionsBinary){1.0f / 3.0f};
}

static DP_UPixelFloat interpolate_pixel_binary(DP_UPixelFloat x,
                                               DP_UPixelFloat y, float t)
{
    DP_UPixelFloat p;
    if (x.a > 0.0f) {
        if (y.a > 0.0f) {
            p.b = lerpf(x.b, y.b, t);
            p.g = lerpf(x.g, y.g, t);
            p.r = lerpf(x.r, y.r, t);
        }
        else {
            p = x;
        }
    }
    else if (y.a > 0.0f) {
        p = y;
    }
    else {
        return DP_upixel_float_zero();
    }
    p.a = lerpf(x.a, y.a, t);
    return p;
}

static DP_UPixelFloat interpolate_4_pixels_binary(DP_UPixelFloat utl,
                                                  DP_UPixelFloat utr,
                                                  DP_UPixelFloat ubl,
                                                  DP_UPixelFloat ubr,
                                                  float distx, float disty)
{
    DP_UPixelFloat uxtop = interpolate_pixel_binary(utl, utr, distx);
    DP_UPixelFloat uxbot = interpolate_pixel_binary(ubl, ubr, distx);
    return interpolate_pixel_binary(uxtop, uxbot, disty);
}

static void find_closest_color(DP_UPixelFloat candidate, DP_UPixelFloat ip,
                               float *in_out_alpha_distance,
                               float *in_out_color_distance,
                               DP_UPixelFloat *in_out_result)
{
    if (candidate.a > 0.0f) {
        float alpha_distance = DP_square_float(candidate.a - in_out_result->a);
        if (alpha_distance <= *in_out_alpha_distance) {
            float color_distance = DP_square_float(candidate.b - ip.b)
                                 + DP_square_float(candidate.g - ip.g)
                                 + DP_square_float(candidate.r - ip.r);
            if (alpha_distance < *in_out_alpha_distance
                || color_distance < *in_out_color_distance) {
                *in_out_alpha_distance = alpha_distance;
                *in_out_color_distance = color_distance;
                in_out_result->b = candidate.b;
                in_out_result->g = candidate.g;
                in_out_result->r = candidate.r;
            }
        }
    }
}

static uint32_t fetch_transformed_pixel_binary(
    int width, int height, const DP_Pixel8 *pixels, double px, double py,
    DP_Pixel8 (*get_pixel)(int, int, const DP_Pixel8 *, int, int),
    DP_ImageTransformOptionsBinary opts)
{
    int x1, y1;
    DP_Pixel8 tl, tr, bl, br;
    get_bilinear_params(width, height, pixels, px, py, &x1, &y1, &tl, &tr, &bl,
                        &br, get_pixel);

    float distx = DP_double_to_float(px) - DP_int_to_float(x1);
    float disty = DP_double_to_float(py) - DP_int_to_float(y1);

    DP_UPixelFloat utl = DP_pixel_float_unpremultiply(DP_pixel8_to_float(tl));
    DP_UPixelFloat utr = DP_pixel_float_unpremultiply(DP_pixel8_to_float(tr));
    DP_UPixelFloat ubl = DP_pixel_float_unpremultiply(DP_pixel8_to_float(bl));
    DP_UPixelFloat ubr = DP_pixel_float_unpremultiply(DP_pixel8_to_float(br));
    DP_UPixelFloat ip =
        interpolate_4_pixels_binary(utl, utr, ubl, ubr, distx, disty);

    float max_a =
        DP_max_float(utl.a, DP_max_float(utr.a, DP_max_float(ubl.a, ubr.a)));
    if (ip.a >= opts.threshold * max_a) {
        float alpha_distance = HUGE_VALF;
        float color_distance = HUGE_VALF;
        DP_UPixelFloat result = ip;
        result.a = max_a;
        find_closest_color(utl, ip, &alpha_distance, &color_distance, &result);
        find_closest_color(utr, ip, &alpha_distance, &color_distance, &result);
        find_closest_color(ubl, ip, &alpha_distance, &color_distance, &result);
        find_closest_color(ubr, ip, &alpha_distance, &color_distance, &result);
        return DP_pixel_float_to_8(DP_pixel_float_premultiply(result)).color;
    }
    else {
        return 0;
    }
}


// SPDX-SnippetBegin
// SPDX-License-Identifier: MIT
// SDPX—SnippetName: CleanEdge pixel art transform algorithm by torcado
// SPDX-SnippetCopyrightText: Copyright (c) 2022 torcado
// SPDX-SnippetComment: Ported from cleanEdge-shadertoy.glsl

// See https://gist.github.com/torcado194/e2794f5a4b22049ac0a41f972d14c329

DP_ImageTransformOptionsCleanEdge
DP_image_transform_options_clean_edge_default(void)
{
    return (DP_ImageTransformOptionsCleanEdge){
        true, true, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f,
    };
}

// The algorithm operates on unpremultiplied float colors, but we keep the
// original color along for the result to not lose precision.
typedef struct DP_CePixel {
    DP_UPixelFloat u;
    uint32_t raw;
} DP_CePixel;

typedef struct DP_CeSlice {
    const DP_CePixel *ub;
    const DP_CePixel *u;
    const DP_CePixel *uf;
    const DP_CePixel *uff;
    const DP_CePixel *b;
    const DP_CePixel *c;
    const DP_CePixel *f;
    const DP_CePixel *ff;
    const DP_CePixel *db;
    const DP_CePixel *d;
    const DP_CePixel *df;
    const DP_CePixel *dff;
    const DP_CePixel *ddb;
    const DP_CePixel *dd;
    const DP_CePixel *ddf;
} DP_CeSlice;

static float ce_dist_sq(DP_UPixelFloat a, DP_UPixelFloat b)
{
    return DP_square_float(a.r - b.r) + DP_square_float(a.g - b.g)
         + DP_square_float(a.b - b.b) + DP_square_float(a.a - b.a);
}

static float ce_cd(const DP_CePixel *a, const DP_CePixel *b)
{
    return sqrtf(ce_dist_sq(a->u, b->u));
}

static bool ce_similar(const DP_CePixel *a, const DP_CePixel *b,
                       float similar_threshold_squared)
{
    return (a->u.a == 0.0f && b->u.a == 0.0f)
        || ce_dist_sq(a->u, b->u) <= similar_threshold_squared;
}

static bool ce_similar3(const DP_CePixel *a, const DP_CePixel *b,
                        const DP_CePixel *c, float similar_threshold_squared)
{
    return ce_similar(a, b, similar_threshold_squared)
        && ce_similar(b, c, similar_threshold_squared);
}

static bool ce_similar4(const DP_CePixel *a, const DP_CePixel *b,
                        const DP_CePixel *c, const DP_CePixel *d,
                        float similar_threshold_squared)
{
    return ce_similar(a, b, similar_threshold_squared)
        && ce_similar(b, c, similar_threshold_squared)
        && ce_similar(c, d, similar_threshold_squared);
}

static float ce_highest_dist_sq(const DP_CePixel *p, float highest_r,
                                float highest_g, float highest_b)
{
    return DP_square_float(p->u.r - highest_r)
         + DP_square_float(p->u.g - highest_g)
         + DP_square_float(p->u.b - highest_b);
}

static bool ce_higher(const DP_CePixel *this_col, const DP_CePixel *other_col,
                      float similar_threshold_squared, float highest_r,
                      float highest_g, float highest_b)
{
    if (ce_similar(this_col, other_col, similar_threshold_squared)) {
        return false;
    }
    else if (this_col->u.a == other_col->u.a) {
        return ce_highest_dist_sq(this_col, highest_r, highest_g, highest_b)
             < ce_highest_dist_sq(other_col, highest_r, highest_g, highest_b);
    }
    else {
        return this_col->u.a > other_col->u.a;
    }
}

static float ce_dist_to_line(float tx, float ty, float x1, float y1, float x2,
                             float y2, float dx, float dy)
{
    float perp_x = y2 - y1;
    float perp_y = -(x2 - x1);
    float to_x = x1 - tx;
    float to_y = y1 - ty;
    float sign = (perp_x * dx + perp_y * dy > 0.0f) ? 1.0f : -1.0f;
    float inv_len = 1.0f / sqrtf(perp_x * perp_x + perp_y * perp_y);
    return sign * (perp_x * to_x + perp_y * to_y) * inv_len;
}

static float ce_line(float x, float y, float dx, float dy, float ax, float ay,
                     float bx, float by, float side)
{
    return ce_dist_to_line(x, y, 0.5f + ax * dx, 0.5f + ay * dy, 0.5f + bx * dx,
                           0.5f + by * dy, side * dx, side * dy);
}

static const DP_CePixel *
ce_slice(float local_x, float local_y, float main_dir_x, float main_dir_y,
         float pdx, float pdy, const DP_CeSlice *s,
         float similar_threshold_squared, float highest_r, float highest_g,
         float highest_b, float line_width, bool slope, bool cleanup)
{
    const DP_CePixel *ub = s->ub;
    const DP_CePixel *u = s->u;
    const DP_CePixel *uf = s->uf;
    const DP_CePixel *uff = s->uff;
    const DP_CePixel *b = s->b;
    const DP_CePixel *c = s->c;
    const DP_CePixel *f = s->f;
    const DP_CePixel *ff = s->ff;
    const DP_CePixel *db = s->db;
    const DP_CePixel *d = s->d;
    const DP_CePixel *df = s->df;
    const DP_CePixel *dff = s->dff;
    const DP_CePixel *ddb = s->ddb;
    const DP_CePixel *dd = s->dd;
    const DP_CePixel *ddf = s->ddf;

    const float min_width = slope ? 0.45f : 0.0f;
    const float max_width = slope ? 1.142f : 1.4f;
    const float lw =
        DP_max_float(min_width, DP_min_float(max_width, line_width));
    const float half_lw = lw / 2.0f;

    // Flip point.
    float x = main_dir_x * (local_x - 0.5f) + 0.5f;
    float y = main_dir_y * (local_y - 0.5f) + 0.5f;

    // Edge detection.
    float dist_against = 4.0f * ce_cd(f, d) + ce_cd(uf, c) + ce_cd(c, db)
                       + ce_cd(ff, df) + ce_cd(df, dd);
    float dist_towards = 4.0f * ce_cd(c, df) + ce_cd(u, f) + ce_cd(f, dff)
                       + ce_cd(b, d) + ce_cd(d, ddf);

    // Equivalent edges edge case.
    bool should_slice = (dist_against < dist_towards)
                     || ((dist_against < dist_towards + 0.001f)
                         && !ce_higher(c, f, similar_threshold_squared,
                                       highest_r, highest_g, highest_b));
    if (ce_similar4(f, d, b, u, similar_threshold_squared)
        && ce_similar4(uf, df, db, ub, similar_threshold_squared)
        && !ce_similar(c, f, similar_threshold_squared)) {
        // Checkerboard edge case.
        should_slice = false;
    }
    if (!should_slice) {
        return NULL;
    }

    if (slope) {
        if (ce_similar3(f, d, db, similar_threshold_squared)
            && !ce_similar3(f, d, b, similar_threshold_squared)
            && !ce_similar(uf, db, similar_threshold_squared)) {
            // Lower shallow 2:1 slant.
            bool flip = false;
            float dist;
            if (ce_similar(c, df, similar_threshold_squared)
                && ce_higher(c, f, similar_threshold_squared, highest_r,
                             highest_g, highest_b)) {
                // Single pixel wide diagonal, don't flip.
            }
            else {
                if (ce_higher(c, f, similar_threshold_squared, highest_r,
                              highest_g, highest_b)) {
                    flip = true;
                }
                if (ce_similar(u, f, similar_threshold_squared)
                    && !ce_similar(c, df, similar_threshold_squared)
                    && !ce_higher(c, u, similar_threshold_squared, highest_r,
                                  highest_g, highest_b)) {
                    flip = true;
                }
            }

            if (flip) {
                dist = lw
                     - ce_line(x, y, pdx, pdy, 1.5f, -1.0f, -0.5f, 0.0f, -1.0f);
            }
            else {
                dist = ce_line(x, y, pdx, pdy, 1.5f, 0.0f, -0.5f, 1.0f, 1.0f);
            }

            if (cleanup && !flip && ce_similar(c, uf, similar_threshold_squared)
                && !(ce_similar3(c, uf, uff, similar_threshold_squared)
                     && !ce_similar3(c, uf, ff, similar_threshold_squared)
                     && !ce_similar(d, uff, similar_threshold_squared))) {
                float dist2 =
                    ce_line(x, y, pdx, pdy, 2.0f, -1.0f, 0.0f, 1.0f, 1.0f);
                dist = DP_min_float(dist, dist2);
            }

            dist -= half_lw;
            return dist <= 0.0f ? (ce_cd(c, f) <= ce_cd(c, d) ? f : d) : NULL;
        }

        if (ce_similar3(uf, f, d, similar_threshold_squared)
            && !ce_similar3(u, f, d, similar_threshold_squared)
            && !ce_similar(uf, db, similar_threshold_squared)) {
            // Forward steep 2:1 slant.
            bool flip = false;
            float dist;
            if (ce_similar(c, df, similar_threshold_squared)
                && ce_higher(c, d, similar_threshold_squared, highest_r,
                             highest_g, highest_b)) {
                // Single pixel wide diagonal, don't flip.
            }
            else {
                if (ce_higher(c, d, similar_threshold_squared, highest_r,
                              highest_g, highest_b)) {
                    flip = true;
                }
                if (ce_similar(b, d, similar_threshold_squared)
                    && !ce_similar(c, df, similar_threshold_squared)
                    && !ce_higher(c, d, similar_threshold_squared, highest_r,
                                  highest_g, highest_b)) {
                    flip = true;
                }
            }

            if (flip) {
                dist = lw
                     - ce_line(x, y, pdx, pdy, 0.0f, -0.5f, -1.0f, 1.5f, -1.0f);
            }
            else {
                dist = ce_line(x, y, pdx, pdy, 1.0f, -0.5f, 0.0f, 1.5f, 1.0f);
            }

            if (cleanup && !flip && ce_similar(c, db, similar_threshold_squared)
                && !(ce_similar3(c, db, ddb, similar_threshold_squared)
                     && !ce_similar3(c, db, dd, similar_threshold_squared)
                     && !ce_similar(f, ddb, similar_threshold_squared))) {
                float dist2 =
                    ce_line(x, y, pdx, pdy, 1.0f, 0.0f, -1.0f, 2.0f, 1.0f);
                dist = DP_min_float(dist, dist2);
            }

            dist -= half_lw;
            return dist <= 0.0f ? (ce_cd(c, f) <= ce_cd(c, d) ? f : d) : NULL;
        }
    }

    if (ce_similar(f, d, similar_threshold_squared)) {
        // 45 degree diagonal.
        bool flip = false;
        float dist;
        if (ce_similar(c, df, similar_threshold_squared)
            && ce_higher(c, f, similar_threshold_squared, highest_r, highest_g,
                         highest_b)) {
            // Single pixel diagonal along neighbors, don't flip.
            if (!ce_similar(c, dd, similar_threshold_squared)
                && !ce_similar(c, ff, similar_threshold_squared)) {
                // Line against triple color stripe edge case.
                flip = true;
            }
        }
        else {
            if (ce_higher(c, f, similar_threshold_squared, highest_r, highest_g,
                          highest_b)) {
                flip = true;
            }
            if (!ce_similar(c, b, similar_threshold_squared)
                && ce_similar4(b, f, d, u, similar_threshold_squared)) {
                flip = true;
            }
        }

        // Single pixel 2:1 slope, flip.
        if (((ce_similar(f, db, similar_threshold_squared)
              && ce_similar3(u, f, df, similar_threshold_squared))
             || (ce_similar(uf, d, similar_threshold_squared)
                 && ce_similar3(b, d, df, similar_threshold_squared)))
            && !ce_similar(c, df, similar_threshold_squared)) {
            flip = true;
        }

        if (flip) {
            dist =
                lw - ce_line(x, y, pdx, pdy, 1.0f, -1.0f, -1.0f, 1.0f, -1.0f);
        }
        else {
            dist = ce_line(x, y, pdx, pdy, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f);
        }

        if (slope && cleanup) {
            bool clean_shallow =
                !flip && ce_similar3(c, uf, uff, similar_threshold_squared)
                && !ce_similar3(c, uf, ff, similar_threshold_squared)
                && !ce_similar(d, uff, similar_threshold_squared);
            if (clean_shallow) {
                float dist2 =
                    ce_line(x, y, pdx, pdy, 1.5f, 0.0f, -0.5f, 1.0f, 1.0f);
                dist = DP_max_float(dist, dist2);
            }

            bool clean_steep =
                !flip && ce_similar3(ddb, db, c, similar_threshold_squared)
                && !ce_similar3(dd, db, c, similar_threshold_squared)
                && !ce_similar(ddb, f, similar_threshold_squared);
            if (clean_steep) {
                float dist2 =
                    ce_line(x, y, pdx, pdy, 1.0f, -0.5f, 0.0f, 1.5f, 1.0f);
                dist = DP_max_float(dist, dist2);
            }
        }

        dist -= half_lw;
        return dist <= 0.0f ? (ce_cd(c, f) <= ce_cd(c, d) ? f : d) : NULL;
    }

    if (slope) {
        if (ce_similar3(ff, df, d, similar_threshold_squared)
            && !ce_similar3(ff, df, c, similar_threshold_squared)
            && !ce_similar(uff, d, similar_threshold_squared)) {
            // Far corner of shallow slant.
            bool flip = false;
            float dist;
            if (ce_similar(f, dff, similar_threshold_squared)
                && ce_higher(f, ff, similar_threshold_squared, highest_r,
                             highest_g, highest_b)) {
                // Single pixel wide diagonal, don't flip.
            }
            else {
                if (ce_higher(f, ff, similar_threshold_squared, highest_r,
                              highest_g, highest_b)) {
                    flip = true;
                }
                if (ce_similar(uf, ff, similar_threshold_squared)
                    && !ce_similar(f, dff, similar_threshold_squared)
                    && !ce_higher(f, uf, similar_threshold_squared, highest_r,
                                  highest_g, highest_b)) {
                    flip = true;
                }
            }

            if (flip) {
                dist = lw
                     - ce_line(x, y, pdx, pdy, 2.5f, -1.0f, 0.5f, 0.0f, -1.0f);
            }
            else {
                dist = ce_line(x, y, pdx, pdy, 2.5f, 0.0f, 0.5f, 1.0f, 1.0f);
            }

            dist -= half_lw;
            return dist <= 0.0f ? (ce_cd(f, ff) <= ce_cd(f, df) ? ff : df)
                                : NULL;
        }

        if (ce_similar3(f, df, dd, similar_threshold_squared)
            && !ce_similar3(c, df, dd, similar_threshold_squared)
            && !ce_similar(f, ddb, similar_threshold_squared)) {
            // Far corner of steep slant.
            bool flip = false;
            float dist;
            if (ce_similar(d, ddf, similar_threshold_squared)
                && ce_higher(d, dd, similar_threshold_squared, highest_r,
                             highest_g, highest_b)) {
                // Single pixel wide diagonal, don't flip.
            }
            else {
                if (ce_higher(d, dd, similar_threshold_squared, highest_r,
                              highest_g, highest_b)) {
                    flip = true;
                }
                if (ce_similar(db, dd, similar_threshold_squared)
                    && !ce_similar(d, ddf, similar_threshold_squared)
                    && !ce_higher(d, dd, similar_threshold_squared, highest_r,
                                  highest_g, highest_b)) {
                    flip = true;
                }
            }

            if (flip) {
                dist = lw
                     - ce_line(x, y, pdx, pdy, 0.0f, 0.5f, -1.0f, 2.5f, -1.0f);
            }
            else {
                dist = ce_line(x, y, pdx, pdy, 1.0f, 0.5f, 0.0f, 2.5f, 1.0f);
            }

            dist -= half_lw;
            return dist <= 0.0f ? (ce_cd(d, df) <= ce_cd(d, dd) ? df : dd)
                                : NULL;
        }
    }

    return NULL;
}

enum DP_CeNeighbor {
    DP_CE_UUB,
    DP_CE_UU,
    DP_CE_UUF,
    DP_CE_UBB,
    DP_CE_UB,
    DP_CE_U,
    DP_CE_UF,
    DP_CE_UFF,
    DP_CE_BB,
    DP_CE_B,
    DP_CE_C,
    DP_CE_F,
    DP_CE_FF,
    DP_CE_DBB,
    DP_CE_DB,
    DP_CE_D,
    DP_CE_DF,
    DP_CE_DFF,
    DP_CE_DDB,
    DP_CE_DD,
    DP_CE_DDF,
    DP_CE_COUNT
};

static uint32_t fetch_transformed_pixel_clean_edge(
    int width, int height, const DP_Pixel8 *pixels, double px, double py,
    DP_Pixel8 (*get_pixel)(int, int, const DP_Pixel8 *, int, int),
    DP_ImageTransformOptionsCleanEdge opts)
{
    double gx = px + 0.5;
    double gy = py + 0.5;
    double fx = floor(gx);
    double fy = floor(gy);
    int cx = DP_double_to_int(fx);
    int cy = DP_double_to_int(fy);
    float local_x = DP_double_to_float(gx - fx);
    float local_y = DP_double_to_float(gy - fy);

    int dx = local_x >= 0.5f ? 1 : -1;
    int dy = local_y >= 0.5f ? 1 : -1;
    float pdx = DP_int_to_float(dx);
    float pdy = DP_int_to_float(dy);

    // Neighbor pixels. Up, down, forward and back relative to quadrant of
    // current location within pixel.
    const int offsets[DP_CE_COUNT][2] = {
        {-1, -2}, // uub
        {0, -2},  // uu
        {1, -2},  // uuf

        // The original code seems to have a typo ubb as {-2, -2}, but that
        // would be uubb, so I corrected it to use -1 for the up direction.
        // The results still look correct, so this seems right enough.
        {-2, -1}, // ubb
        {-1, -1}, // ub
        {0, -1},  // u
        {1, -1},  // uf
        {2, -1},  // uff

        {-2, 0}, // bb
        {-1, 0}, // b
        {0, 0},  // c
        {1, 0},  // f
        {2, 0},  // ff

        {-2, 1}, // dbb
        {-1, 1}, // db
        {0, 1},  // d
        {1, 1},  // df
        {2, 1},  // dff

        {-1, 2}, // ddb
        {0, 2},  // dd
        {1, 2},  // ddf
    };

    DP_Pixel8 raw[DP_CE_COUNT];
    bool flat = true;
    for (int i = 0; i < DP_CE_COUNT; ++i) {
        raw[i] = get_pixel(width, height, pixels, cx + offsets[i][0] * dx,
                           cy + offsets[i][1] * dy);
        if (flat) {
            flat = raw[i].color == raw[DP_CE_C].color;
        }
    }

    // No point in bothering with any of this if the colors are all the same.
    if (flat) {
        return raw[DP_CE_C].color;
    }

    DP_CePixel p[DP_CE_COUNT];
    for (int i = 0; i < DP_CE_COUNT; ++i) {
        p[i].raw = raw[i].color;
        p[i].u = DP_pixel_float_unpremultiply(DP_pixel8_to_float(raw[i]));
    }

    // Corner, back and up slices, slices from neighbor pixels will only ever
    // reach these 3 quadrants.
    DP_CeSlice c_slice = {
        .ub = &p[DP_CE_UB],
        .u = &p[DP_CE_U],
        .uf = &p[DP_CE_UF],
        .uff = &p[DP_CE_UFF],
        .b = &p[DP_CE_B],
        .c = &p[DP_CE_C],
        .f = &p[DP_CE_F],
        .ff = &p[DP_CE_FF],
        .db = &p[DP_CE_DB],
        .d = &p[DP_CE_D],
        .df = &p[DP_CE_DF],
        .dff = &p[DP_CE_DFF],
        .ddb = &p[DP_CE_DDB],
        .dd = &p[DP_CE_DD],
        .ddf = &p[DP_CE_DDF],
    };

    DP_CeSlice b_slice = {
        .ub = &p[DP_CE_UF],
        .u = &p[DP_CE_U],
        .uf = &p[DP_CE_UB],
        .uff = &p[DP_CE_UBB],
        .b = &p[DP_CE_F],
        .c = &p[DP_CE_C],
        .f = &p[DP_CE_B],
        .ff = &p[DP_CE_BB],
        .db = &p[DP_CE_DF],
        .d = &p[DP_CE_D],
        .df = &p[DP_CE_DB],
        .dff = &p[DP_CE_DBB],
        .ddb = &p[DP_CE_DDF],
        .dd = &p[DP_CE_DD],
        .ddf = &p[DP_CE_DDB],
    };

    DP_CeSlice u_slice = {
        .ub = &p[DP_CE_DB],
        .u = &p[DP_CE_D],
        .uf = &p[DP_CE_DF],
        .uff = &p[DP_CE_DFF],
        .b = &p[DP_CE_B],
        .c = &p[DP_CE_C],
        .f = &p[DP_CE_F],
        .ff = &p[DP_CE_FF],
        .db = &p[DP_CE_UB],
        .d = &p[DP_CE_U],
        .df = &p[DP_CE_UF],
        .dff = &p[DP_CE_UFF],
        .ddb = &p[DP_CE_UUB],
        .dd = &p[DP_CE_UU],
        .ddf = &p[DP_CE_UUF],
    };

    float similar_threshold_squared = DP_square_float(opts.similar_threshold);
    const DP_CePixel *result = &p[DP_CE_C];
    const DP_CePixel *s;

    s = ce_slice(local_x, local_y, 1.0f, 1.0f, pdx, pdy, &c_slice,
                 similar_threshold_squared, opts.highest_r, opts.highest_g,
                 opts.highest_b, opts.line_width, opts.slope, opts.cleanup);
    if (s) {
        result = s;
    }

    s = ce_slice(local_x, local_y, -1.0f, 1.0f, pdx, pdy, &b_slice,
                 similar_threshold_squared, opts.highest_r, opts.highest_g,
                 opts.highest_b, opts.line_width, opts.slope, opts.cleanup);
    if (s) {
        result = s;
    }

    s = ce_slice(local_x, local_y, 1.0f, -1.0f, pdx, pdy, &u_slice,
                 similar_threshold_squared, opts.highest_r, opts.highest_g,
                 opts.highest_b, opts.line_width, opts.slope, opts.cleanup);
    if (s) {
        result = s;
    }

    return result->raw;
}

// SPDX-SnippetEnd


static uint32_t fetch_transformed_pixel(
    DP_ImageTransformOptions opts, int width, int height,
    const DP_Pixel8 *pixels, double px, double py,
    DP_Pixel8 (*get_pixel)(int, int, const DP_Pixel8 *, int, int))
{
    switch (opts.interpolation) {
    case DP_MSG_TRANSFORM_REGION_MODE_NEAREST:
        return fetch_transformed_pixel_nearest(width, height, pixels, px, py,
                                               get_pixel);
    case DP_MSG_TRANSFORM_REGION_MODE_BINARY:
        return fetch_transformed_pixel_binary(width, height, pixels, px, py,
                                              get_pixel, opts.binary);
    case DP_MSG_TRANSFORM_REGION_MODE_CLEAN_EDGE:
        return fetch_transformed_pixel_clean_edge(width, height, pixels, px, py,
                                                  get_pixel, opts.clean_edge);
    default:
        return fetch_transformed_pixel_bilinear(width, height, pixels, px, py,
                                                get_pixel);
    }
}

static uint32_t fetch_transformed_pixel_clamp(DP_ImageTransformOptions opts,
                                              int width, int height,
                                              const DP_Pixel8 *pixels,
                                              double px, double py)
{
    return fetch_transformed_pixel(opts, width, height, pixels, px, py,
                                   get_pixel_clamp);
}

static uint32_t fetch_transformed_pixel_blank(DP_ImageTransformOptions opts,
                                              int width, int height,
                                              const DP_Pixel8 *pixels,
                                              double px, double py)
{
    return fetch_transformed_pixel(opts, width, height, pixels, px, py,
                                   get_pixel_blank);
}

DP_ImageTransformOptions DP_image_transform_options_default(int interpolation)
{
    DP_ImageTransformOptions opts;
    switch (interpolation) {
    case DP_MSG_TRANSFORM_REGION_MODE_NEAREST:
        opts.interpolation = DP_MSG_TRANSFORM_REGION_MODE_NEAREST;
        break;
    case DP_MSG_TRANSFORM_REGION_MODE_BINARY:
        opts.interpolation = DP_MSG_TRANSFORM_REGION_MODE_BINARY;
        opts.binary = DP_image_transform_options_binary_default();
        break;
    case DP_MSG_TRANSFORM_REGION_MODE_CLEAN_EDGE:
        opts.interpolation = DP_MSG_TRANSFORM_REGION_MODE_CLEAN_EDGE;
        opts.clean_edge = DP_image_transform_options_clean_edge_default();
        break;
    default:
        opts.interpolation = DP_MSG_TRANSFORM_REGION_MODE_BILINEAR;
        break;
    }
    return opts;
}

float DP_image_transform_epsilon(int interpolation)
{
    switch (interpolation) {
    case DP_MSG_TRANSFORM_REGION_MODE_NEAREST:
        return 0.5f;
    default:
        return 0.001f;
    }
}

uint32_t DP_image_transform_fetch_clamp(DP_ImageTransformOptions opts,
                                        int width, int height,
                                        const uint32_t *pixels, double px,
                                        double py)
{
    return fetch_transformed_pixel_clamp(opts, width, height,
                                         (const DP_Pixel8 *)pixels, px, py);
}

uint32_t DP_image_transform_fetch_blank(DP_ImageTransformOptions opts,
                                        int width, int height,
                                        const uint32_t *pixels, double px,
                                        double py)
{
    return fetch_transformed_pixel_blank(opts, width, height,
                                         (const DP_Pixel8 *)pixels, px, py);
}

static DP_Pixel8 *
fetch_transformed_pixels(int width, int height, const DP_Pixel8 *pixels,
                         DP_Transform tf, DP_ImageTransformOptions opts, int x,
                         int y, int length, DP_Pixel8 *out_buffer)
{
    double *m = tf.matrix;
    double fdx = m[0];
    double fdy = m[1];
    double fdw = m[2];
    double cx = DP_int_to_double(x) + 0.5;
    double cy = DP_int_to_double(y) + 0.5;
    double fx = m[3] * cy + m[0] * cx + m[6];
    double fy = m[4] * cy + m[1] * cx + m[7];
    double fw = m[5] * cy + m[2] * cx + m[8];
    DP_Pixel8 *end = out_buffer + length;
    DP_Pixel8 *b = out_buffer;

    while (b < end) {
        double iw = fw == 0.0 ? 1.0 : 1.0 / fw;
        double px = fx * iw - 0.5;
        double py = fy * iw - 0.5;
        b->color =
            fetch_transformed_pixel_clamp(opts, width, height, pixels, px, py);

        fx += fdx;
        fy += fdy;
        fw += fdw;
        // Force increment to avoid division by zero.
        if (fw == 0.0) {
            fw += fdw;
        }
        ++b;
    }

    return out_buffer;
}

static uint8_t get_span_opacity(int interpolation, int coverage)
{
    switch (interpolation) {
    case DP_MSG_TRANSFORM_REGION_MODE_NEAREST:
    case DP_MSG_TRANSFORM_REGION_MODE_BINARY:
    case DP_MSG_TRANSFORM_REGION_MODE_CLEAN_EDGE:
        return coverage < 128 ? 0u : 255u;
    default:
        return DP_int_to_uint8(CLAMP(coverage, 0, 255));
    }
}

static void render_spans(int count, const DP_FT_Span *spans, void *user)
{
    struct DP_RenderSpansData *rsd = user;
    int src_width = rsd->src_width;
    int src_height = rsd->src_height;
    const DP_Pixel8 *src_pixels = rsd->src_pixels;
    int dst_width = rsd->dst_width;
    DP_Pixel8 *dst_pixels = rsd->dst_pixels;
    DP_Transform tf = rsd->tf;
    DP_ImageTransformOptions opts = rsd->opts;
    DP_Pixel8 *buffer = rsd->buffer;

    int coverage = 0;
    while (count) {
        if (!spans->len) {
            ++spans;
            --count;
            continue;
        }
        int x = spans->x;
        int y = spans->y;
        int right = x + spans->len;

        // compute length of adjacent spans
        for (int i = 1; i < count && spans[i].y == y && spans[i].x == right;
             ++i) {
            right += spans[i].len;
        }
        int length = right - x;

        while (length) {
            int l = DP_min_int(length, DP_DRAW_CONTEXT_TRANSFORM_BUFFER_SIZE);
            length -= l;

            DP_Pixel8 *dst = dst_pixels + y * dst_width + x;
            DP_Pixel8 *src = fetch_transformed_pixels(
                src_width, src_height, src_pixels, tf, opts, x, y, l, buffer);
            int offset = 0;
            while (l > 0) {
                if (x == spans->x) { // new span?
                    coverage = (spans->coverage * 256) >> 8;
                }

                int pr = spans->x + spans->len;
                int pl = DP_min_int(l, pr - x);
                uint8_t span_opacity =
                    get_span_opacity(opts.interpolation, coverage);
                DP_blend_pixels8(dst + offset, src + offset, pl, span_opacity);

                l -= pl;
                x += pl;
                offset += pl;

                if (x == pr) { // done with current span?
                    ++spans;
                    --count;
                }
            }
        }
    }
}


static DP_FT_Vector transform_outline_point(DP_Transform tf, double x, double y)
{
    DP_Vec2 v = DP_transform_xy(tf, x, y);
    return (DP_FT_Vector){DP_double_to_int(v.x * 64.0 + 0.5),
                          DP_double_to_int(v.y * 64.0 + 0.5)};
}

bool DP_image_transform_draw(int src_width, int src_height,
                             const DP_Pixel8 *src_pixels, DP_DrawContext *dc,
                             DP_Image *dst_img, DP_Transform tf,
                             DP_ImageTransformOptions opts)
{
    DP_Transform delta = DP_transform_make(1.0, 0.0, 0.0, 0.0, 1.0, 0.0,
                                           1.0 / 65536.0, 1.0 / 65536.0, 1.0);
    DP_MaybeTransform mtf = DP_transform_invert(DP_transform_mul(delta, tf));
    if (!mtf.valid) {
        DP_error_set("Failed to invert fill transform matrix");
        return false;
    }

    DP_FT_Raster gray_raster;
    if (DP_ft_grays_raster.raster_new(&gray_raster) != 0) {
        DP_error_set("Failed to initialize transform rasterer");
        return false;
    }

    int dst_width = DP_image_width(dst_img);
    int dst_height = DP_image_height(dst_img);
    struct DP_RenderSpansData rsd = {src_width,
                                     src_height,
                                     src_pixels,
                                     dst_width,
                                     dst_height,
                                     DP_image_pixels(dst_img),
                                     DP_transform_transpose(mtf.tf),
                                     opts,
                                     DP_draw_context_transform_buffer(dc)};

    DP_FT_Vector points[5];
    double w = DP_int_to_double(src_width);
    double h = DP_int_to_double(src_height);
    points[0] = transform_outline_point(tf, 0.0, 0.0);
    points[1] = transform_outline_point(tf, w, 0.0);
    points[2] = transform_outline_point(tf, w, h);
    points[3] = transform_outline_point(tf, 0.0, h);
    points[4] = points[0];

    char tags[5] = {DP_FT_CURVE_TAG_ON, DP_FT_CURVE_TAG_ON, DP_FT_CURVE_TAG_ON,
                    DP_FT_CURVE_TAG_ON, DP_FT_CURVE_TAG_ON};
    int contours[1] = {4};
    DP_FT_Outline outline = {1, 5, points, tags, contours, 0};
    DP_FT_BBox clip_box = {0, 0, dst_width, dst_height};

    size_t raster_pool_size;
    unsigned char *raster_pool =
        DP_draw_context_raster_pool(dc, &raster_pool_size);
    // Qt makes sure to align the buffer address here. I don't think we need to
    // do that, since we always allocate with malloc, which is guaranteed to
    // return something with maximum alignment, while Qt uses a stack buffer.

    DP_ft_grays_raster.raster_reset(gray_raster, raster_pool,
                                    DP_size_to_ulong(raster_pool_size));

    DP_FT_Raster_Params params = {0};
    params.source = &outline;
    params.flags = DP_FT_RASTER_FLAG_CLIP;
    params.user = &rsd;
    params.clip_box = clip_box;

    bool done = false;
    int rendered_spans = 0;

    while (!done) {
        params.flags |= (DP_FT_RASTER_FLAG_AA | DP_FT_RASTER_FLAG_DIRECT);
        params.gray_spans = render_spans;
        params.skip_spans = rendered_spans;
        int error = DP_ft_grays_raster.raster_render(gray_raster, &params);

        if (error == ErrRaster_OutOfMemory) {
            // Try again with more memory, skipping already rendered spans.
            raster_pool_size *= 2;
            if (raster_pool_size > DP_DRAW_CONTEXT_RASTER_POOL_MAX_SIZE) {
                DP_error_set("Failed to rasterize transformed image");
                break;
            }

            rendered_spans += DP_gray_rendered_spans(gray_raster);

            raster_pool =
                DP_draw_context_raster_pool_resize(dc, raster_pool_size);

            DP_ft_grays_raster.raster_done(gray_raster);
            if (DP_ft_grays_raster.raster_new(&gray_raster) != 0) {
                DP_error_set("Failed to reinitialize transform rasterer");
                break;
            }
            DP_ft_grays_raster.raster_reset(gray_raster, raster_pool,
                                            DP_size_to_ulong(raster_pool_size));
        }
        else {
            DP_ft_grays_raster.raster_done(gray_raster);
            done = true;
        }
    }

    return done;
}
