/*
 * Copyright (C) 2022 askmeaboutloom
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
 * This code is wholly based on the Qt framework's raster paint engine
 * implementation, using it under the GNU General Public License, version 3.
 * See 3rdparty/licenses/qt/license.GPL3 for details.
 */
#ifndef DPENGINE_IMAGE_TRANSFORM_H
#define DPENGINE_IMAGE_TRANSFORM_H
#include <dpcommon/common.h>
#include <dpcommon/geom.h>

typedef struct DP_DrawContext DP_DrawContext;
typedef struct DP_Image DP_Image;
typedef union DP_Pixel8 DP_Pixel8;

typedef struct DP_ImageTransformOptionsBinary {
    float threshold;
} DP_ImageTransformOptionsBinary;

DP_ImageTransformOptionsBinary DP_image_transform_options_binary_default(void);

// SPDX-SnippetBegin
// SPDX-License-Identifier: MIT
// SDPX—SnippetName: CleanEdge pixel art transform algorithm by torcado
// SPDX-SnippetCopyrightText: Copyright (c) 2022 torcado
// SPDX-SnippetComment: Ported from cleanEdge-shadertoy.glsl

typedef struct DP_ImageTransformOptionsCleanEdge {
    // Enables 2:1 slopes, otherwise only uses 45 degree slopes.
    bool slope;
    // Cleans up small detail slope transitions if slop is enabled. If only
    // using for rotation, cleanup has negligable effect and should be disabled
    // for speed.
    bool cleanup;
    // How close two colors should be to be considered "similar". Can group
    // shapes of visually similar colors, but creates some artifacting and
    // should be kept as low as possible.
    float similar_threshold;
    // The color with the highest priority. Other colors will be tested based on
    // distance to this color to determine which colors take priority for
    // overlaps.
    float highest_r;
    float highest_g;
    float highest_b;
    // Not documented in the original code, but it's how thick pixel lines are
    // considered to be.
    float line_width;
} DP_ImageTransformOptionsCleanEdge;

DP_ImageTransformOptionsCleanEdge
DP_image_transform_options_clean_edge_default(void);

// SPDX-SnippetEnd

typedef struct DP_ImageTransformOptions {
    int interpolation;
    union {
        int dummy;
        DP_ImageTransformOptionsBinary binary;
        DP_ImageTransformOptionsCleanEdge clean_edge;
    } DP_ANONYMOUS(params);
} DP_ImageTransformOptions;

DP_ImageTransformOptions DP_image_transform_options_default(int interpolation);


float DP_image_transform_epsilon(int interpolation);

// Fetches a pixel with the given interpolation, when reaching outside of the
// image the x and y values are clamped.
uint32_t DP_image_transform_fetch_clamp(DP_ImageTransformOptions opts,
                                        int width, int height,
                                        const uint32_t *pixels, double px,
                                        double py);

// Fetches a pixel with the given interpolation, when reaching outside of the
// image the pixel will be considered blank.
uint32_t DP_image_transform_fetch_blank(DP_ImageTransformOptions opts,
                                        int width, int height,
                                        const uint32_t *pixels, double px,
                                        double py);

bool DP_image_transform_draw(int src_width, int src_height,
                             const DP_Pixel8 *src_pixels, DP_DrawContext *dc,
                             DP_Image *dst_img, DP_Transform tf,
                             DP_ImageTransformOptions opts) DP_MUST_CHECK;


#endif
