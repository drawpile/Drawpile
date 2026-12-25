// SPDX-License-Identifier: GPL-3.0-or-later
#include "save.h"
#include "image_impex.h"
#include "image_png.h"
#include "save_psd.h"
#include "zip_archive.h"
#include <dpcommon/atomic.h>
#include <dpcommon/common.h>
#include <dpcommon/conversions.h>
#include <dpcommon/file.h>
#include <dpcommon/geom.h>
#include <dpcommon/output.h>
#include <dpcommon/perf.h>
#include <dpcommon/threading.h>
#include <dpcommon/worker.h>
#include <dpengine/annotation.h>
#include <dpengine/annotation_list.h>
#include <dpengine/canvas_state.h>
#include <dpengine/document_metadata.h>
#include <dpengine/draw_context.h>
#include <dpengine/image.h>
#include <dpengine/key_frame.h>
#include <dpengine/layer_content.h>
#include <dpengine/layer_group.h>
#include <dpengine/layer_list.h>
#include <dpengine/layer_props.h>
#include <dpengine/layer_props_list.h>
#include <dpengine/ops.h>
#include <dpengine/project.h>
#include <dpengine/selection.h>
#include <dpengine/tile.h>
#include <dpengine/tile_iterator.h>
#include <dpengine/timeline.h>
#include <dpengine/track.h>
#include <dpengine/view_mode.h>
#include <dpmsg/blend_mode.h>
#include <dpmsg/ids.h>
#include <dpmsg/messages.h>
#include <uthash_inc.h>

#define DP_PERF_CONTEXT "save"


const DP_SaveFormat *DP_save_supported_formats(void)
{
    static const char *dppr_ext[] = {"dppr", NULL};
    static const char *dpcs_ext[] = {"dpcs", NULL};
    static const char *ora_ext[] = {"ora", NULL};
    static const char *png_ext[] = {"png", NULL};
    static const char *jpeg_ext[] = {"jpg", "jpeg", NULL};
    static const char *qoi_ext[] = {"qoi", NULL};
    static const char *webp_ext[] = {"webp", NULL};
    static const char *psd_ext[] = {"psd", NULL};
    static const DP_SaveFormat formats[] = {
        {DP_SAVE_IMAGE_PROJECT, "Drawpile Project", dppr_ext},
        {DP_SAVE_IMAGE_PROJECT_CANVAS, "Drawpile Canvas", dpcs_ext},
        {DP_SAVE_IMAGE_ORA, "OpenRaster", ora_ext},
        {DP_SAVE_IMAGE_PNG, "PNG", png_ext},
        {DP_SAVE_IMAGE_JPEG, "JPEG", jpeg_ext},
        {DP_SAVE_IMAGE_QOI, "QOI", qoi_ext},
        {DP_SAVE_IMAGE_WEBP, "WEBP", webp_ext},
        {DP_SAVE_IMAGE_PSD, "Photoshop Document", psd_ext},
        {DP_SAVE_IMAGE_UNKNOWN, NULL, NULL},
    };
    return formats;
}


DP_SaveImageType DP_save_image_type_guess(const char *path)
{
    if (!path) {
        DP_error_set("Null path given");
        return DP_SAVE_IMAGE_UNKNOWN;
    }

    const char *dot = strrchr(path, '.');
    if (!dot) {
        DP_error_set("No file extension to guess image type from: %s", path);
        return DP_SAVE_IMAGE_UNKNOWN;
    }

    const char *ext = dot + 1;
    if (DP_str_equal_lowercase(ext, "dppr")) {
        return DP_SAVE_IMAGE_PROJECT;
    }
    else if (DP_str_equal_lowercase(ext, "dpcs")) {
        return DP_SAVE_IMAGE_PROJECT_CANVAS;
    }
    else if (DP_str_equal_lowercase(ext, "ora")) {
        return DP_SAVE_IMAGE_ORA;
    }
    else if (DP_str_equal_lowercase(ext, "png")) {
        return DP_SAVE_IMAGE_PNG;
    }
    else if (DP_str_equal_lowercase(ext, "jpg")
             || DP_str_equal_lowercase(ext, "jpeg")) {
        return DP_SAVE_IMAGE_JPEG;
    }
    else if (DP_str_equal_lowercase(ext, "psd")) {
        return DP_SAVE_IMAGE_PSD;
    }
    else if (DP_str_equal_lowercase(ext, "webp")) {
        return DP_SAVE_IMAGE_WEBP;
    }
    else if (DP_str_equal_lowercase(ext, "qoi")) {
        return DP_SAVE_IMAGE_QOI;
    }
    else {
        DP_error_set("Unknown image format in '%s'", path);
        return DP_SAVE_IMAGE_UNKNOWN;
    }
}

const char *DP_save_image_type_name(DP_SaveImageType type)
{
    switch (type) {
    case DP_SAVE_IMAGE_ORA:
        return "ORA";
    case DP_SAVE_IMAGE_PNG:
        return "PNG";
    case DP_SAVE_IMAGE_PSD:
        return "PSD";
    case DP_SAVE_IMAGE_JPEG:
        return "JPEG";
    case DP_SAVE_IMAGE_WEBP:
        return "WEBP";
    case DP_SAVE_IMAGE_PROJECT_CANVAS:
        return "DPCS";
    case DP_SAVE_IMAGE_QOI:
        return "QOI";
    case DP_SAVE_IMAGE_PROJECT:
        return "DPPR";
    case DP_SAVE_IMAGE_UNKNOWN:
        break;
    }
    return "UNKNOWN";
}

bool DP_save_check_type_dimensions(DP_CanvasState *cs, DP_SaveImageType type)
{
    return DP_save_check_dimensions(cs, DP_save_image_type_max_dimension(type));
}

int DP_save_image_type_max_dimension(DP_SaveImageType type)
{
    switch (type) {
    case DP_SAVE_IMAGE_ORA:
    case DP_SAVE_IMAGE_PNG:
    case DP_SAVE_IMAGE_PROJECT_CANVAS:
    case DP_SAVE_IMAGE_QOI:
    case DP_SAVE_IMAGE_PROJECT:
        return 2147483647;
    case DP_SAVE_IMAGE_PSD:
        return 30000;
    case DP_SAVE_IMAGE_JPEG:
        return 65535;
    case DP_SAVE_IMAGE_WEBP:
        return 16384;
    case DP_SAVE_IMAGE_UNKNOWN:
        break;
    }
    DP_warn("Unknown save image type %d", (int)type);
    return INT_MAX;
}

bool DP_save_check_width_height(int width, int height, int max_dimension)
{
    bool width_in_bounds = width > 0 && width <= max_dimension;
    bool height_in_bounds = height > 0 && height <= max_dimension;
    if (width_in_bounds) {
        if (height_in_bounds) {
            return true;
        }
        else {
            DP_error_set("Canvas height %d out of bounds [1, %d]", height,
                         max_dimension);
            return false;
        }
    }
    else if (height_in_bounds) {
        DP_error_set("Canvas width %d out of bounds [1, %d]", width,
                     max_dimension);
        return false;
    }
    else {
        DP_error_set("Canvas width %d and height %d out of bounds [1, %d]",
                     width, height, max_dimension);
        return false;
    }
}

bool DP_save_check_dimensions(DP_CanvasState *cs, int max_dimension)
{
    int width = cs ? DP_canvas_state_width(cs) : 0;
    int height = cs ? DP_canvas_state_height(cs) : 0;
    return DP_save_check_width_height(width, height, max_dimension);
}

bool DP_save_image_type_is_flat_image(DP_SaveImageType type)
{
    switch (type) {
    case DP_SAVE_IMAGE_ORA:
    case DP_SAVE_IMAGE_PSD:
    case DP_SAVE_IMAGE_PROJECT_CANVAS:
    case DP_SAVE_IMAGE_PROJECT:
        return false;
    case DP_SAVE_IMAGE_PNG:
    case DP_SAVE_IMAGE_JPEG:
    case DP_SAVE_IMAGE_WEBP:
    case DP_SAVE_IMAGE_QOI:
        return true;
    case DP_SAVE_IMAGE_UNKNOWN:
        break;
    }
    DP_warn("Unknown save format %d", type);
    return true;
}


DP_SaveContext DP_save_context_make(DP_CanvasState *cs, DP_DrawContext *dc,
                                    DP_SaveImageType type, const char *path)
{
    return (DP_SaveContext){
        {
            cs,
            dc,
            type,
            0,
            path,
            NULL,
            NULL,
            NULL,
            NULL,
        },
        {
            DP_SAVE_RESULT_BAD_ARGUMENTS,
        },
    };
}

DP_SaveContext DP_save_flatten_context_make(DP_CanvasState *cs,
                                            DP_DrawContext *dc)
{
    return DP_save_context_make(cs, dc, DP_SAVE_IMAGE_UNKNOWN, NULL);
}


static DP_CanvasState *crop_canvas(DP_CanvasState *cs, DP_Rect crop)
{
    DP_Rect canvas_area = DP_rect_make(0, 0, DP_canvas_state_width(cs),
                                       DP_canvas_state_height(cs));
    int top = DP_rect_top(canvas_area) - DP_rect_top(crop);
    int right = -(DP_rect_right(canvas_area) - DP_rect_right(crop));
    int bottom = -(DP_rect_bottom(canvas_area) - DP_rect_bottom(crop));
    int left = DP_rect_left(canvas_area) - DP_rect_left(crop);
    if (top == 0 && right == 0 && bottom == 0 && left == 0) {
        return cs; // Nothing to do.
    }

    // This doesn't handle non-solid-color background tiles correctly, but
    // that's a really wonky feature that only exists in MyPaint to begin with.
    // Drawpile doesn't let you set them and nobody uses it, so whatever.
    DP_CanvasState *next_cs =
        DP_ops_canvas_resize(cs, 0, top, right, bottom, left);
    DP_canvas_state_decref(cs);
    return next_cs;
}

static bool is_annotation_on_canvas(DP_CanvasState *cs, DP_Annotation *a)
{
    int canvas_width = DP_canvas_state_width(cs);
    int canvas_height = DP_canvas_state_height(cs);
    DP_Rect canvas_rect = DP_rect_make(0, 0, canvas_width, canvas_height);

    int annotation_x = DP_annotation_x(a);
    int annotation_y = DP_annotation_y(a);
    int annotation_width = DP_annotation_width(a);
    int annotation_height = DP_annotation_height(a);
    DP_Rect annotation_rect = DP_rect_make(annotation_x, annotation_y,
                                           annotation_width, annotation_height);

    return DP_rect_intersects(canvas_rect, annotation_rect);
}

static DP_CanvasState *delete_cropped_annotations(DP_CanvasState *cs)
{
    DP_TransientCanvasState *tcs = NULL;
    DP_TransientAnnotationList *tal = NULL;

    DP_AnnotationList *al = DP_canvas_state_annotations_noinc(cs);
    int count = DP_annotation_list_count(al);
    int target_index = 0;
    for (int i = 0; i < count; ++i) {
        DP_Annotation *a = DP_annotation_list_at_noinc(al, i);
        if (is_annotation_on_canvas(cs, a)) {
            ++target_index;
        }
        else {
            if (!tcs) {
                tcs = DP_transient_canvas_state_new(cs);
                tal = DP_transient_canvas_state_transient_annotations(tcs, 0);
            }
            DP_transient_annotation_list_delete_at(tal, target_index);
        }
    }

    if (tcs) {
        DP_canvas_state_decref(cs);
        return DP_transient_canvas_state_persist(tcs);
    }
    else {
        return cs;
    }
}

static DP_LayerContent *get_selection_content(DP_CanvasState *cs,
                                              int selection_id)
{
    unsigned int context_id;
    int element_id;
    if (DP_layer_id_selection_ids(selection_id, &context_id, &element_id)) {
        DP_Selection *sel =
            DP_canvas_state_selection_search_noinc(cs, context_id, element_id);
        if (sel) {
            return DP_selection_content_noinc(sel);
        }
    }
    return NULL;
}

static void mask_layers_recursive(DP_TransientLayerList *tll,
                                  DP_LayerContent *sel_lc)
{
    int count = DP_transient_layer_list_count(tll);
    for (int i = 0; i < count; ++i) {
        DP_LayerListEntry *lle = DP_transient_layer_list_at_noinc(tll, i);
        if (DP_layer_list_entry_is_group(lle)) {
            DP_TransientLayerGroup *tlg =
                DP_transient_layer_list_transient_group_at_noinc(tll, i);
            mask_layers_recursive(
                DP_transient_layer_group_transient_children(tlg, 0), sel_lc);
        }
        else {
            DP_TransientLayerContent *tlc =
                DP_transient_layer_list_transient_content_at_noinc(tll, i);
            if (DP_transient_layer_content_has_sublayers(tlc)) {
                DP_transient_layer_content_merge_all_sublayers(tlc, 0u);
            }
            DP_transient_layer_content_mask_with(tlc, 0u, sel_lc);
        }
    }
}

static DP_CanvasState *mask_canvas(DP_CanvasState *cs, DP_LayerContent *sel_lc)
{
    DP_TransientCanvasState *tcs = DP_transient_canvas_state_new(cs);
    mask_layers_recursive(DP_transient_canvas_state_transient_layers(tcs, 0),
                          sel_lc);
    return DP_transient_canvas_state_persist(tcs);
}

static DP_CanvasState *crop_mask_canvas(DP_SaveContext *sc)
{
    DP_CanvasState *cs = DP_canvas_state_incref(sc->in.cs);

    DP_Rect *crop = sc->in.crop_or_null;
    bool should_crop = crop && !DP_rect_empty(*crop);
    if (should_crop) {
        cs = crop_canvas(cs, *crop);
        if (!cs) {
            return NULL;
        }

        // The user probably doesn't want a bunch of annotations floating in the
        // void beyond the cropped area, so delete those.
        cs = delete_cropped_annotations(cs);
        if (!cs) {
            return NULL;
        }
    }

    DP_LayerContent *sel_lc =
        get_selection_content(cs, sc->in.mask_selection_id);
    if (sel_lc) {
        cs = mask_canvas(cs, sel_lc);
        if (!cs) {
            return NULL;
        }
    }

    return cs;
}


typedef struct DP_SaveOraLayer {
    int layer_id;
    int index;
    int offset_x, offset_y;
    UT_hash_handle hh;
} DP_SaveOraLayer;

typedef struct DP_SaveOraContext {
    DP_ZipWriter *zw;
    DP_SaveOraLayer *layers;
    int clipping_groups;
    struct {
        size_t capacity;
        char *buffer;
    } string;
} DP_SaveOraContext;

static DP_SaveOraLayer *save_ora_context_layer_insert(DP_SaveOraContext *c,
                                                      int layer_id, int index)
{
    DP_SaveOraLayer *sol = DP_malloc(sizeof(*sol));
    sol->layer_id = layer_id;
    sol->index = index;
    sol->offset_x = 0;
    sol->offset_y = 0;
    HASH_ADD_INT(c->layers, layer_id, sol);
    return sol;
}

static int save_ora_context_index_get(DP_SaveOraContext *c, int layer_id)
{
    DP_SaveOraLayer *sol;
    HASH_FIND_INT(c->layers, &layer_id, sol);
    if (sol) {
        return sol->index;
    }
    else {
        DP_warn("Layer id %d not found in save index", layer_id);
        return -1;
    }
}

static void save_ora_context_offsets_get(DP_SaveOraContext *c, int layer_id,
                                         int *out_offset_x, int *out_offset_y)
{
    DP_SaveOraLayer *sol;
    HASH_FIND_INT(c->layers, &layer_id, sol);
    if (sol) {
        *out_offset_x = sol->offset_x;
        *out_offset_y = sol->offset_y;
    }
    else {
        *out_offset_x = 0;
        *out_offset_y = 0;
    }
}

static const char *save_ora_context_format(DP_SaveOraContext *c,
                                           const char *fmt, ...)
    DP_FORMAT(2, 3);

static const char *save_ora_context_format(DP_SaveOraContext *c,
                                           const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(c->string.buffer, c->string.capacity, fmt, ap);
    va_end(ap);

    size_t size = DP_int_to_size(len + 1);
    if (size > c->string.capacity) {
        c->string.buffer = DP_realloc(c->string.buffer, size);
        c->string.capacity = size;
        va_start(ap, fmt);
        vsnprintf(c->string.buffer, c->string.capacity, fmt, ap);
        va_end(ap);
    }

    return c->string.buffer;
}

static void save_ora_context_dispose(DP_SaveOraContext *c)
{
    DP_free(c->string.buffer);
    DP_SaveOraLayer *sol, *tmp;
    HASH_ITER(hh, c->layers, sol, tmp) {
        HASH_DEL(c->layers, sol);
        DP_free(sol);
    }
}


static bool ora_store_mimetype(DP_ZipWriter *zw)
{
    const char *mimetype = "image/openraster";
    return DP_zip_writer_add_file(zw, "mimetype", mimetype, strlen(mimetype),
                                  false, false);
}

static bool ora_store_png(DP_SaveOraContext *c, const char *name,
                          bool (*write_png)(void *, DP_Output *), void *user)
{
    DP_Output *output = DP_mem_output_new(64, true);
    if (!write_png(user, output)) {
        DP_output_free(output);
        return false;
    }

    void *buffer = DP_output_buffer(output);
    size_t size = DP_output_buffer_size(output);
    DP_output_free_on_close_set(output, false);
    DP_output_free(output);

    return DP_zip_writer_add_file(c->zw, name, buffer, size, false, true);
}

struct DP_OraWriteUpixelsParams {
    DP_UPixel8 *pixels;
    int width;
    int height;
};

static bool ora_write_png_upixels(void *user, DP_Output *output)
{
    struct DP_OraWriteUpixelsParams *params = user;
    return DP_image_png_write_unpremultiplied(output, params->width,
                                              params->height, params->pixels);
}

static bool ora_store_png_upixels(DP_SaveOraContext *c, DP_UPixel8 *pixels,
                                  int width, int height, const char *name)
{
    static DP_UPixel8 null_pixels[] = {{0}};
    struct DP_OraWriteUpixelsParams params =
        pixels ? (struct DP_OraWriteUpixelsParams){pixels, width, height}
               : (struct DP_OraWriteUpixelsParams){null_pixels, 1, 1};
    return ora_store_png(c, name, ora_write_png_upixels, &params);
}

static bool ora_write_png_image(void *user, DP_Output *output)
{
    DP_Image *img = user;
    return DP_image_write_png(img, output);
}

static bool ora_store_png_image(DP_SaveOraContext *c, DP_Image *img,
                                const char *name)
{
    return img ? ora_store_png(c, name, ora_write_png_image, img)
               : ora_store_png_upixels(c, NULL, 0, 0, name);
}

static bool ora_store_layer(DP_SaveOraContext *c, DP_LayerContent *lc,
                            DP_SaveOraLayer *sol)
{
    int width, height;
    DP_UPixel8 *pixels = DP_layer_content_to_upixels8_cropped(
        lc, false, &sol->offset_x, &sol->offset_y, &width, &height);
    const char *name =
        save_ora_context_format(c, "data/layer-%04x.png", sol->layer_id);
    bool ok = ora_store_png_upixels(c, pixels, width, height, name);
    DP_free(pixels);
    return ok;
}

static bool ora_store_layers(DP_SaveOraContext *c, int *next_index,
                             DP_LayerList *ll, DP_LayerPropsList *lpl)
{
    int count = DP_layer_list_count(ll);
    DP_ASSERT(DP_layer_props_list_count(lpl) == count);
    bool in_clipping_group = false;
    for (int i = count - 1; i >= 0; --i) {
        DP_LayerProps *lp = DP_layer_props_list_at_noinc(lpl, i);

        // Clipping groups create an implicit group, so the indexes get
        // bumped by one when reading the file.
        if (DP_layer_props_clip(lp)) {
            if (!in_clipping_group) {
                ++*next_index;
                in_clipping_group = true;
            }
        }
        else {
            in_clipping_group = false;
        }

        DP_SaveOraLayer *sol = save_ora_context_layer_insert(
            c, DP_layer_props_id(lp), (*next_index)++);

        DP_LayerListEntry *lle = DP_layer_list_at_noinc(ll, i);
        if (DP_layer_list_entry_is_group(lle)) {
            DP_LayerGroup *lg = DP_layer_list_entry_group_noinc(lle);
            DP_LayerList *child_ll = DP_layer_group_children_noinc(lg);
            DP_LayerPropsList *child_lpl = DP_layer_props_children_noinc(lp);
            if (!ora_store_layers(c, next_index, child_ll, child_lpl)) {
                return false;
            }
        }
        else {
            DP_LayerContent *lc = DP_layer_list_entry_content_noinc(lle);
            if (!ora_store_layer(c, lc, sol)) {
                return false;
            }
        }
    }
    return true;
}

static bool ora_store_background(DP_SaveOraContext *c, DP_CanvasState *cs)
{
    DP_Tile *t = DP_canvas_state_background_tile_noinc(cs);
    if (t && !DP_tile_blank(t)) {
        DP_UPixel8 *tile_pixels =
            DP_malloc(sizeof(*tile_pixels) * DP_TILE_LENGTH);
        DP_pixels15_to_8_unpremultiply(tile_pixels, DP_tile_pixels(t),
                                       DP_TILE_LENGTH);
        if (!ora_store_png_upixels(c, tile_pixels, DP_TILE_SIZE, DP_TILE_SIZE,
                                   "data/background-tile.png")) {
            DP_free(tile_pixels);
            return false;
        }

        int width = DP_max_int(1, DP_canvas_state_width(cs));
        int height = DP_max_int(1, DP_canvas_state_height(cs));
        DP_UPixel8 *pixels = DP_malloc(sizeof(*pixels) * DP_int_to_size(width)
                                       * DP_int_to_size(height));

        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                int tx = x % DP_TILE_SIZE;
                int ty = y % DP_TILE_SIZE;
                pixels[y * width + x] = tile_pixels[ty * DP_TILE_SIZE + tx];
            }
        }
        DP_free(tile_pixels);

        bool ok = ora_store_png_upixels(c, pixels, width, height,
                                        "data/background.png");
        DP_free(pixels);
        return ok;
    }
    return true;
}

static bool ora_store_merged(DP_SaveOraContext *c, DP_CanvasState *cs,
                             DP_DrawContext *dc)
{
    DP_Image *img = DP_canvas_state_to_flat_image(
        cs, DP_FLAT_IMAGE_RENDER_FLAGS, NULL, NULL);
    if (!img) {
        return false;
    }

    if (!ora_store_png_image(c, img, "mergedimage.png")) {
        DP_image_free(img);
        return false;
    }

    DP_Image *thumb;
    if (!DP_image_thumbnail(img, dc, 256, 256,
                            DP_IMAGE_SCALE_INTERPOLATION_FAST_BILINEAR,
                            &thumb)) {
        DP_image_free(img);
        return false;
    }

    bool ok =
        ora_store_png_image(c, thumb ? thumb : img, "Thumbnails/thumbnail.png");
    DP_free(thumb);
    DP_free(img);
    return ok;
}

#define ORA_APPEND_ATTR(C, OUTPUT, KEY, ...)                            \
    do {                                                                \
        DP_Output *_output = (OUTPUT);                                  \
        DP_OUTPUT_PRINT_LITERAL(_output, " " KEY "=\"");                \
        const char *_value = save_ora_context_format((C), __VA_ARGS__); \
        size_t _len = strlen(_value);                                   \
        for (size_t _i = 0; _i < _len; ++_i) {                          \
            switch (_value[_i]) {                                       \
            case '<':                                                   \
                DP_OUTPUT_PRINT_LITERAL(_output, "&lt;");               \
                break;                                                  \
            case '>':                                                   \
                DP_OUTPUT_PRINT_LITERAL(_output, "&gt;");               \
                break;                                                  \
            case '&':                                                   \
                DP_OUTPUT_PRINT_LITERAL(_output, "&amp;");              \
                break;                                                  \
            case '"':                                                   \
                DP_OUTPUT_PRINT_LITERAL(_output, "&quot;");             \
                break;                                                  \
            case '\'':                                                  \
                DP_OUTPUT_PRINT_LITERAL(_output, "&apos;");             \
                break;                                                  \
            default:                                                    \
                DP_output_write(_output, &_value[_i], 1);               \
                break;                                                  \
            }                                                           \
        }                                                               \
        DP_OUTPUT_PRINT_LITERAL(_output, "\"");                         \
    } while (0)

static void ora_write_name_attr(DP_SaveOraContext *c, DP_Output *output,
                                const char *value)
{
    if (value && value[0] != '\0') {
        ORA_APPEND_ATTR(c, output, "name", "%s", value);
    }
}

static void ora_write_layer_title(DP_SaveOraContext *c, DP_Output *output,
                                  DP_LayerProps *lp)
{
    ora_write_name_attr(c, output, DP_layer_props_title(lp, NULL));
}

static void ora_write_layer_props_xml(DP_SaveOraContext *c, DP_Output *output,
                                      DP_LayerProps *lp, bool clipping_group,
                                      bool force_alpha_preserve)
{
    double opacity =
        DP_uint16_to_double(DP_layer_props_opacity(lp)) / (double)DP_BIT15;
    ORA_APPEND_ATTR(c, output, "opacity", "%.4f", opacity);

    if (clipping_group) {
        int i = ++c->clipping_groups;
        ORA_APPEND_ATTR(c, output, "name", "__clippinggroup%d", i);
    }
    else {
        ora_write_layer_title(c, output, lp);
    }

    if (DP_layer_props_hidden(lp)) {
        DP_OUTPUT_PRINT_LITERAL(output, " visibility=\"hidden\"");
    }

    int blend_mode = DP_layer_props_blend_mode(lp);
    if (blend_mode == DP_BLEND_MODE_NORMAL && force_alpha_preserve) {
        blend_mode = DP_BLEND_MODE_RECOLOR;
    }

    if (blend_mode != DP_BLEND_MODE_NORMAL) {
        ORA_APPEND_ATTR(c, output, "composite-op", "%s",
                        DP_blend_mode_ora_name(blend_mode));
    }

    // The Recolor blend mode is saved as src-atop, which is alpha-preserving
    // per its definition, so it doesn't get the extra attribute.
    if ((force_alpha_preserve || DP_blend_mode_preserves_alpha(blend_mode))
        && blend_mode != DP_BLEND_MODE_RECOLOR) {
        DP_OUTPUT_PRINT_LITERAL(output, " alpha-preserve=\"true\"");
    }

    if (DP_layer_props_censored_remote(lp)) {
        DP_OUTPUT_PRINT_LITERAL(output, " drawpile:censored=\"true\"");
    }

    if (DP_layer_props_censored_local(lp)) {
        DP_OUTPUT_PRINT_LITERAL(output, " drawpile:censored-local=\"true\"");
    }

    uint16_t sketch_opacity = DP_layer_props_sketch_opacity(lp);
    if (sketch_opacity != 0) {
        ORA_APPEND_ATTR(c, output, "drawpile:sketch-opacity", "%.4f",
                        DP_uint16_to_double(sketch_opacity) / (double)DP_BIT15);
        ORA_APPEND_ATTR(c, output, "drawpile:sketch-tint", "#%08x",
                        DP_uint32_to_uint(DP_layer_props_sketch_tint(lp)));
    }
}

static DP_LayerProps *ora_clip_base(DP_LayerPropsList *lpl, int start)
{
    DP_ASSERT(start >= 0);
    DP_LayerProps *lp;
    for (int i = start; i >= 0; --i) {
        lp = DP_layer_props_list_at_noinc(lpl, i);
        if (!DP_layer_props_clip(DP_layer_props_list_at_noinc(lpl, i))) {
            break;
        }
    }
    return lp;
}

static void ora_write_layers_xml(DP_SaveOraContext *c, DP_Output *output,
                                 DP_LayerList *ll, DP_LayerPropsList *lpl)
{
    int count = DP_layer_list_count(ll);
    DP_ASSERT(DP_layer_props_list_count(lpl) == count);
    DP_LayerProps *clip_base_lp = NULL;
    for (int i = count - 1; i >= 0; --i) {
        DP_LayerListEntry *lle = DP_layer_list_at_noinc(ll, i);
        DP_LayerProps *lp = DP_layer_props_list_at_noinc(lpl, i);
        bool clip = DP_layer_props_clip(lp);
        if (clip && !clip_base_lp) {
            clip_base_lp = ora_clip_base(lpl, i);
            DP_OUTPUT_PRINT_LITERAL(output, "<stack");
            ora_write_layer_props_xml(c, output, clip_base_lp, true, false);
            DP_OUTPUT_PRINT_LITERAL(output, " isolation=\"isolate\"");
            DP_OUTPUT_PRINT_LITERAL(output,
                                    " drawpile:clipping-group=\"true\"");
            if (DP_layer_props_clip(clip_base_lp)) {
                DP_OUTPUT_PRINT_LITERAL(output,
                                        " drawpile:clip-bottom=\"true\"");
            }
            DP_OUTPUT_PRINT_LITERAL(output, ">");
        }

        bool in_clip = clip_base_lp != NULL;
        bool is_clip_base = in_clip && lp == clip_base_lp;
        if (DP_layer_list_entry_is_group(lle)) {
            DP_OUTPUT_PRINT_LITERAL(output, "<stack");

            if (is_clip_base) {
                ora_write_layer_title(c, output, lp);
            }
            else {
                ora_write_layer_props_xml(c, output, lp, false, in_clip);
            }

            if (DP_layer_props_isolated(lp)) {
                DP_OUTPUT_PRINT_LITERAL(output, " isolation=\"isolate\"");
            }

            DP_LayerGroup *lg = DP_layer_list_entry_group_noinc(lle);
            DP_LayerList *child_ll = DP_layer_group_children_noinc(lg);
            if (DP_layer_list_count(child_ll) == 0) {
                DP_OUTPUT_PRINT_LITERAL(output, "/>");
            }
            else {
                DP_OUTPUT_PRINT_LITERAL(output, ">");
                ora_write_layers_xml(c, output, child_ll,
                                     DP_layer_props_children_noinc(lp));
                DP_OUTPUT_PRINT_LITERAL(output, "</stack>");
            }
        }
        else {
            DP_OUTPUT_PRINT_LITERAL(output, "<layer");
            int layer_id = DP_layer_props_id(lp);
            ORA_APPEND_ATTR(c, output, "src", "data/layer-%04x.png", layer_id);
            int offset_x, offset_y;
            save_ora_context_offsets_get(c, layer_id, &offset_x, &offset_y);
            if (offset_x != 0) {
                ORA_APPEND_ATTR(c, output, "x", "%d", offset_x);
            }
            if (offset_y != 0) {
                ORA_APPEND_ATTR(c, output, "y", "%d", offset_y);
            }

            if (is_clip_base) {
                ora_write_layer_title(c, output, lp);
            }
            else {
                ora_write_layer_props_xml(c, output, lp, false, in_clip);
            }

            DP_OUTPUT_PRINT_LITERAL(output, "/>");
        }

        if (is_clip_base) {
            DP_OUTPUT_PRINT_LITERAL(output, "</stack>");
            clip_base_lp = NULL;
        }
    }
}

static void ora_write_background_xml(DP_Output *output, DP_Tile *t)
{
    if (t && !DP_tile_blank(t)) {
        DP_OUTPUT_PRINT_LITERAL(
            output, "<layer name=\"Background\" src=\"data/background.png\" "
                    "mypaint:background-tile=\"data/background-tile.png\"/>");
    }
}

static const char *ora_annotation_valign_name(int valign)
{
    switch (valign) {
    case DP_ANNOTATION_VALIGN_TOP:
        return "top";
    case DP_ANNOTATION_VALIGN_CENTER:
        return "center";
    case DP_ANNOTATION_VALIGN_BOTTOM:
        return "bottom";
    default:
        DP_warn("Unknown annotation valign %d", valign);
        return NULL;
    }
}

static void ora_write_cdata_content(DP_Output *output, const char *text)
{
    const char *start = text;
    const char *p;
    while ((p = strstr(start, "]]>")) != NULL) {
        size_t offset = (size_t)(p - start + 2);
        DP_output_write(output, start, offset);
        DP_OUTPUT_PRINT_LITERAL(output, "]]><![CDATA[");
        start += offset;
    }
    DP_output_print(output, start);
}

static void ora_write_annotations_xml(DP_SaveOraContext *c, DP_Output *output,
                                      DP_AnnotationList *al)
{
    int count = DP_annotation_list_count(al);
    if (count != 0) {
        DP_OUTPUT_PRINT_LITERAL(output, "<drawpile:annotations>");
        for (int i = 0; i < count; ++i) {
            DP_Annotation *a = DP_annotation_list_at_noinc(al, i);
            DP_OUTPUT_PRINT_LITERAL(output, "<drawpile:a");
            ORA_APPEND_ATTR(c, output, "x", "%d", DP_annotation_x(a));
            ORA_APPEND_ATTR(c, output, "y", "%d", DP_annotation_y(a));
            ORA_APPEND_ATTR(c, output, "w", "%d", DP_annotation_width(a));
            ORA_APPEND_ATTR(c, output, "h", "%d", DP_annotation_height(a));
            ORA_APPEND_ATTR(
                c, output, "bg", "#%08x",
                DP_uint32_to_uint(DP_annotation_background_color(a)));

            const char *valign =
                ora_annotation_valign_name(DP_annotation_valign(a));
            if (valign) {
                ORA_APPEND_ATTR(c, output, "valign", "%s", valign);
            }

            if (DP_annotation_alias(a)) {
                DP_OUTPUT_PRINT_LITERAL(output, " alias=\"true\"");
            }

            if (DP_annotation_rasterize(a)) {
                DP_OUTPUT_PRINT_LITERAL(output, " rasterize=\"true\"");
            }

            DP_OUTPUT_PRINT_LITERAL(output, "><![CDATA[");
            ora_write_cdata_content(output, DP_annotation_text(a, NULL));
            DP_OUTPUT_PRINT_LITERAL(output, "]]></drawpile:a>");
        }
        DP_OUTPUT_PRINT_LITERAL(output, "</drawpile:annotations>");
    }
}

static void ora_write_key_frame_layer_xml(DP_SaveOraContext *c,
                                          DP_Output *output,
                                          const DP_KeyFrameLayer *kfl)
{
    int index = save_ora_context_index_get(c, kfl->layer_id);
    if (index != -1) {
        DP_OUTPUT_PRINT_LITERAL(output, "<drawpile:keyframelayer");
        ORA_APPEND_ATTR(c, output, "layer", "%d", index);
        if (DP_key_frame_layer_hidden(kfl)) {
            ORA_APPEND_ATTR(c, output, "hidden", "true");
        }
        if (DP_key_frame_layer_revealed(kfl)) {
            ORA_APPEND_ATTR(c, output, "revealed", "true");
        }
        DP_OUTPUT_PRINT_LITERAL(output, "/>");
    }
}

static void ora_write_key_frame_xml(DP_SaveOraContext *c, DP_Output *output,
                                    int frame, DP_KeyFrame *kf)
{
    DP_OUTPUT_PRINT_LITERAL(output, "<drawpile:keyframe");
    ORA_APPEND_ATTR(c, output, "frame", "%d", frame);
    int layer_id = DP_key_frame_layer_id(kf);
    int index = layer_id == 0 ? -1 : save_ora_context_index_get(c, layer_id);
    if (index != -1) {
        ORA_APPEND_ATTR(c, output, "layer", "%d", index);
    }
    ora_write_name_attr(c, output, DP_key_frame_title(kf, NULL));

    int layer_count;
    const DP_KeyFrameLayer *kfls = DP_key_frame_layers(kf, &layer_count);
    if (layer_count > 0) {
        DP_OUTPUT_PRINT_LITERAL(output, ">");
        for (int i = 0; i < layer_count; ++i) {
            ora_write_key_frame_layer_xml(c, output, &kfls[i]);
        }
        DP_OUTPUT_PRINT_LITERAL(output, "</drawpile:keyframe>");
    }
    else {
        DP_OUTPUT_PRINT_LITERAL(output, "/>");
    }
}

static void ora_write_track_xml(DP_SaveOraContext *c, DP_Output *output,
                                DP_Track *t)
{
    DP_OUTPUT_PRINT_LITERAL(output, "<drawpile:track");
    ora_write_name_attr(c, output, DP_track_title(t, NULL));
    int key_frame_count = DP_track_key_frame_count(t);
    if (key_frame_count > 0) {
        DP_OUTPUT_PRINT_LITERAL(output, ">");
        for (int i = 0; i < key_frame_count; ++i) {
            ora_write_key_frame_xml(c, output,
                                    DP_track_frame_index_at_noinc(t, i),
                                    DP_track_key_frame_at_noinc(t, i));
        }
        DP_OUTPUT_PRINT_LITERAL(output, "</drawpile:track>");
    }
    else {
        DP_OUTPUT_PRINT_LITERAL(output, "/>");
    }
}

static void ora_write_timeline_xml(DP_SaveOraContext *c, DP_Output *output,
                                   DP_CanvasState *cs)
{
    DP_DocumentMetadata *dm = DP_canvas_state_metadata_noinc(cs);
    int frame_count = DP_document_metadata_frame_count(dm);
    DP_Timeline *tl = DP_canvas_state_timeline_noinc(cs);
    int track_count = DP_timeline_track_count(tl);
    if (frame_count > 0 && track_count > 0) {
        DP_OUTPUT_PRINT_LITERAL(output, "<drawpile:timeline");
        ORA_APPEND_ATTR(c, output, "frames", "%d", frame_count);

        int first, last;
        if (DP_document_metadata_effective_frame_range(dm, &first, &last)) {
            ORA_APPEND_ATTR(c, output, "first", "%d", first);
            ORA_APPEND_ATTR(c, output, "last", "%d", last);
        }

        DP_OUTPUT_PRINT_LITERAL(output, ">");
        for (int i = 0; i < track_count; ++i) {
            ora_write_track_xml(c, output, DP_timeline_track_at_noinc(tl, i));
        }
        DP_OUTPUT_PRINT_LITERAL(output, "</drawpile:timeline>");
    }
}

static char *ora_write_xml(DP_SaveOraContext *c, DP_CanvasState *cs,
                           size_t *out_size)
{
    DP_Output *output = DP_mem_output_new(1024, false);

    DP_OUTPUT_PRINT_LITERAL(
        output, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
                "<image xmlns:drawpile=\"http://drawpile.net/\" "
                "xmlns:mypaint=\"http://mypaint.org/ns/openraster\"");
    ORA_APPEND_ATTR(c, output, "w", "%d", DP_canvas_state_width(cs));
    ORA_APPEND_ATTR(c, output, "h", "%d", DP_canvas_state_height(cs));
    ORA_APPEND_ATTR(c, output, "version", "0.0.6");
    DP_DocumentMetadata *dm = DP_canvas_state_metadata_noinc(cs);
    ORA_APPEND_ATTR(c, output, "xres", "%d", DP_document_metadata_dpix(dm));
    ORA_APPEND_ATTR(c, output, "yres", "%d", DP_document_metadata_dpiy(dm));
    ORA_APPEND_ATTR(c, output, "drawpile:framerate", "%d",
                    DP_document_metadata_framerate(dm));
    ORA_APPEND_ATTR(c, output, "drawpile:framefrac", "%d",
                    DP_document_metadata_framerate_fraction(dm));
    DP_OUTPUT_PRINT_LITERAL(output, ">");

    DP_OUTPUT_PRINT_LITERAL(output, "<stack>");
    ora_write_layers_xml(c, output, DP_canvas_state_layers_noinc(cs),
                         DP_canvas_state_layer_props_noinc(cs));
    ora_write_background_xml(output, DP_canvas_state_background_tile_noinc(cs));
    DP_OUTPUT_PRINT_LITERAL(output, "</stack>");

    ora_write_annotations_xml(c, output, DP_canvas_state_annotations_noinc(cs));
    ora_write_timeline_xml(c, output, cs);

    DP_OUTPUT_PRINT_LITERAL(output, "</image>");

    *out_size = DP_output_buffer_size(output);
    char *buffer = DP_output_buffer(output);
    DP_output_free(output);
    return buffer;
}

static bool ora_store_xml(DP_SaveOraContext *c, DP_CanvasState *cs)
{
    size_t size;
    char *buffer = ora_write_xml(c, cs, &size);
    return DP_zip_writer_add_file(c->zw, "stack.xml", buffer, size, true, true);
}

static DP_SaveResult save_ora(DP_SaveContext *sc, DP_CanvasState *cs)
{
    if (!DP_save_check_type_dimensions(cs, DP_SAVE_IMAGE_ORA)) {
        return false;
    }

    const char *path = sc->in.path;
    DP_ZipWriter *zw = DP_zip_writer_new(path);
    if (!zw) {
        DP_warn("Save '%s': %s", path, DP_error());
        return DP_SAVE_RESULT_OPEN_ERROR;
    }

    bool base_ok = ora_store_mimetype(zw) && DP_zip_writer_add_dir(zw, "data")
                && DP_zip_writer_add_dir(zw, "Thumbnails");
    if (!base_ok) {
        DP_warn("Save '%s': %s", path, DP_error());
        DP_zip_writer_free_abort(zw);
        return DP_SAVE_RESULT_WRITE_ERROR;
    }

    DP_SaveOraContext c = {zw, NULL, 0, {0, NULL}};
    int next_index = 0;
    bool content_ok =
        ora_store_layers(&c, &next_index, DP_canvas_state_layers_noinc(cs),
                         DP_canvas_state_layer_props_noinc(cs))
        && ora_store_background(&c, cs) && ora_store_merged(&c, cs, sc->in.dc)
        && ora_store_xml(&c, cs);
    save_ora_context_dispose(&c);
    if (!content_ok) {
        DP_warn("Save '%s': %s", path, DP_error());
        DP_zip_writer_free_abort(zw);
        return DP_SAVE_RESULT_WRITE_ERROR;
    }

    if (!DP_zip_writer_free_finish(zw)) {
        DP_warn("Save '%s': %s", path, DP_error());
        return DP_SAVE_RESULT_WRITE_ERROR;
    }

    return DP_SAVE_RESULT_SUCCESS;
}


static DP_SaveResult save_png(DP_Image *img, DP_Output *output)
{
    bool ok = DP_image_write_png(img, output);
    if (ok) {
        return DP_SAVE_RESULT_SUCCESS;
    }
    else {
        DP_warn("Save PNG: %s", DP_error());
        return DP_SAVE_RESULT_WRITE_ERROR;
    }
}

static DP_SaveResult save_jpeg(DP_Image *img, DP_Output *output)
{
    bool ok = DP_image_write_jpeg(img, output);
    if (ok) {
        return DP_SAVE_RESULT_SUCCESS;
    }
    else {
        DP_warn("Save JPEG: %s", DP_error());
        return DP_SAVE_RESULT_WRITE_ERROR;
    }
}

static DP_SaveResult save_webp(DP_Image *img, DP_Output *output)
{
    bool ok = DP_image_write_webp(img, output);
    if (ok) {
        return DP_SAVE_RESULT_SUCCESS;
    }
    else {
        DP_warn("Save WEBP: %s", DP_error());
        return DP_SAVE_RESULT_WRITE_ERROR;
    }
}

static DP_SaveResult save_qoi(DP_Image *img, DP_Output *output)
{
    bool ok = DP_image_write_qoi(img, output);
    if (ok) {
        return DP_SAVE_RESULT_SUCCESS;
    }
    else {
        DP_warn("Save QOI: %s", DP_error());
        return DP_SAVE_RESULT_WRITE_ERROR;
    }
}


static DP_Pixel8 get_background_pixel(DP_CanvasState *cs)
{
    DP_Tile *t = DP_canvas_state_background_tile_noinc(cs);
    DP_Pixel15 p;
    if (DP_tile_same_pixel(t, &p)) {
        return DP_pixel15_to_8(p);
    }
    else {
        return (DP_Pixel8){0};
    }
}

static void fill_outside_image(DP_CanvasState *cs, DP_Image *img, DP_Rect area,
                               DP_Pixel8 background_pixel)
{
    int canvas_width = DP_canvas_state_width(cs);
    int canvas_height = DP_canvas_state_height(cs);
    int area_width = DP_rect_width(area);
    int area_height = DP_rect_height(area);

    int left = DP_clamp_int(-DP_rect_left(area), 0, area_width);
    int right = DP_clamp_int(canvas_width - DP_rect_left(area), 0, area_width);
    int top = DP_clamp_int(-DP_rect_top(area), 0, area_height);
    int bottom =
        DP_clamp_int(canvas_height - DP_rect_top(area), 0, area_height);

    for (int y = 0; y < top; ++y) {
        for (int x = 0; x < area_width; ++x) {
            DP_image_pixel_at_set(img, x, y, background_pixel);
        }
    }

    for (int y = top; y < bottom; ++y) {
        for (int x = 0; x < left; ++x) {
            DP_image_pixel_at_set(img, x, y, background_pixel);
        }
    }

    for (int y = top; y < bottom; ++y) {
        for (int x = right; x < area_width; ++x) {
            DP_image_pixel_at_set(img, x, y, background_pixel);
        }
    }

    for (int y = bottom; y < area_height; ++y) {
        for (int x = 0; x < area_width; ++x) {
            DP_image_pixel_at_set(img, x, y, background_pixel);
        }
    }
}

static void blend_annotation(DP_Pixel8 *restrict dst, DP_Rect dst_rect,
                             const DP_Pixel8 *restrict src, DP_Rect src_rect)
{
    int dst_x = DP_rect_x(dst_rect);
    int dst_y = DP_rect_y(dst_rect);
    int dst_width = DP_rect_width(dst_rect);
    int src_x = DP_rect_x(src_rect);
    int src_y = DP_rect_y(src_rect);
    int src_width = DP_rect_width(src_rect);
    DP_Rect rect = DP_rect_intersection(dst_rect, src_rect);
    int stride = DP_rect_width(rect);
    for (int y = rect.y1; y <= rect.y2; ++y) {
        DP_blend_pixels8(dst + (y - dst_y) * dst_width + (rect.x1 - dst_x),
                         src + (y - src_y) * src_width + (rect.x1 - src_x),
                         stride, 255);
    }
}

static void bake_annotations(DP_AnnotationList *al, DP_DrawContext *dc,
                             DP_Image *img, DP_Rect area,
                             DP_SaveBakeAnnotationFn bake_annotation,
                             void *user)
{
    int annotation_count = DP_annotation_list_count(al);
    for (int i = 0; i < annotation_count; ++i) {
        DP_Annotation *a = DP_annotation_list_at_noinc(al, i);
        int width = DP_annotation_width(a);
        int height = DP_annotation_height(a);
        DP_Rect annotation_rect =
            DP_rect_make(DP_annotation_x(a), DP_annotation_y(a), width, height);
        if (DP_rect_intersects(area, annotation_rect)) {
            size_t size = DP_int_to_size(width) * DP_int_to_size(height)
                        * sizeof(DP_Pixel8);
            void *buffer = DP_draw_context_pool_require(dc, size);
            if (bake_annotation(user, a, buffer)) {
                blend_annotation(DP_image_pixels(img), area, buffer,
                                 annotation_rect);
            }
        }
    }
}

static void mask_image(DP_Image *img, DP_LayerContent *sel_lc, DP_Rect area,
                       DP_Pixel8 background_pixel)
{
    DP_TileIterator ti = DP_tile_iterator_make(
        DP_layer_content_width(sel_lc), DP_layer_content_height(sel_lc), area);
    while (DP_tile_iterator_next(&ti)) {
        DP_Tile *t = DP_layer_content_tile_at_noinc(sel_lc, ti.col, ti.row);
        if (!t) {
            // Blank selection tile, clear everything in the image here.
            DP_TileIntoDstIterator tidi = DP_tile_into_dst_iterator_make(&ti);
            while (DP_tile_into_dst_iterator_next(&tidi)) {
                DP_image_pixel_at_set(img, tidi.dst_x, tidi.dst_y,
                                      background_pixel);
            }
        }
        else if (!DP_tile_opaque_ident(t)) {
            // Apply the selection mask to the image by interpolating between it
            // and the background. The background may be fully or partially
            // transparent, so it's not just a matter of putting it on top.
            DP_TileIntoDstIterator tidi = DP_tile_into_dst_iterator_make(&ti);
            while (DP_tile_into_dst_iterator_next(&tidi)) {
                uint8_t k = DP_channel15_to_8(
                    DP_tile_pixel_at(t, tidi.tile_x, tidi.tile_y).a);
                switch (k) {
                case 0:
                    DP_image_pixel_at_set(img, tidi.dst_x, tidi.dst_y,
                                          background_pixel);
                    break;
                case 255:
                    break;
                default:
                    DP_image_pixel_at_set(
                        img, tidi.dst_x, tidi.dst_y,
                        DP_lerp_pixel8(
                            DP_image_pixel_at(img, tidi.dst_x, tidi.dst_y),
                            background_pixel, k));
                    break;
                }
            }
        }
    }
}

static void bake_mask_image(DP_CanvasState *cs, DP_DrawContext *dc,
                            DP_Image *img, DP_Rect area, int mask_selection_id,
                            DP_SaveBakeAnnotationFn bake_annotation, void *user,
                            bool include_background)
{
    // We only handle single background colors here. Nobody actually uses
    // the wonky 64x64 MyPaint background textures and Drawpile gives no
    // interface to set them, so we don't really care that much.
    DP_Pixel8 background_pixel =
        include_background ? get_background_pixel(cs) : (DP_Pixel8){0};

    // The crop area may extend outside of the image, which causes it to end up
    // blank. Fill it with the background color if that's not also blank.
    if (background_pixel.color != 0u) {
        fill_outside_image(cs, img, area, background_pixel);
    }

    if (bake_annotation && dc) {
        bake_annotations(DP_canvas_state_annotations_noinc(cs), dc, img, area,
                         bake_annotation, user);
    }

    DP_LayerContent *sel_lc = get_selection_content(cs, mask_selection_id);
    if (sel_lc) {
        mask_image(img, sel_lc, area, background_pixel);
    }
}

static DP_SaveResult flatten(DP_SaveContext *sc, bool include_background,
                             bool check_type, DP_Image **out_img)
{
    DP_CanvasState *cs = sc->in.cs;
    DP_Rect *crop = sc->in.crop_or_null;
    DP_Rect area;
    if (crop && !DP_rect_empty(*crop)) {
        area = *crop;
    }
    else {
        area = DP_rect_make(0, 0, DP_canvas_state_width(cs),
                            DP_canvas_state_height(cs));
    }

    if (!DP_rect_valid(area)
        || (check_type
            && !DP_save_check_width_height(
                DP_rect_width(area), DP_rect_height(area),
                DP_save_image_type_max_dimension(sc->in.type)))) {
        return DP_SAVE_RESULT_BAD_DIMENSIONS;
    }

    unsigned int flags = DP_FLAT_IMAGE_RENDER_FLAGS;
    if (!include_background) {
        flags &= ~DP_FLAT_IMAGE_INCLUDE_BACKGROUND;
    }

    DP_Image *img =
        DP_canvas_state_to_flat_image(cs, flags, crop, sc->in.vmf_or_null);
    if (!img) {
        return DP_SAVE_RESULT_FLATTEN_ERROR;
    }

    // The image should always have the same dimensions as we asked for, but
    // let's make sure. If it doesn't, we'll keep going with the save, but skip
    // the size-dependent annotation baking and selection masking.
    bool img_dimensions_ok = DP_image_width(img) == DP_rect_width(area)
                          && DP_image_height(img) == DP_rect_height(area);
    if (img_dimensions_ok) {
        bake_mask_image(cs, sc->in.dc, img, area, sc->in.mask_selection_id,
                        sc->in.bake_annotation, sc->in.user,
                        include_background);
    }
    else {
        DP_warn("Flat image has the wrong dimensions");
    }

    *out_img = img;
    return DP_SAVE_RESULT_SUCCESS;
}

DP_Image *DP_save_flatten(DP_SaveContext *sc, bool include_background)
{
    if (sc && sc->in.cs) {
        DP_Image *img = NULL;
        sc->out.result = flatten(sc, include_background, false, &img);
        return img;
    }
    else {
        sc->out.result = DP_SAVE_RESULT_BAD_DIMENSIONS;
        return NULL;
    }
}

static DP_SaveResult save_flat_image(DP_SaveContext *sc,
                                     DP_SaveResult (*save_fn)(DP_Image *,
                                                              DP_Output *))
{
    DP_Image *img = NULL;
    DP_SaveResult result = flatten(sc, true, true, &img);
    if (!img) {
        return result;
    }

    DP_Output *output = DP_file_output_save_new_from_path(sc->in.path);
    if (output) {
        result = save_fn(img, output);
        DP_output_free(output);
    }
    else {
        DP_warn("Save: %s", DP_error());
        result = DP_SAVE_RESULT_OPEN_ERROR;
    }

    DP_image_free(img);
    return result;
}


static DP_SaveResult save_project_canvas(DP_SaveContext *sc, DP_CanvasState *cs)
{
    int result = DP_project_canvas_save(cs, sc->in.path,
                                        DP_image_write_project_thumbnail, NULL);
    switch (result) {
    case 0:
        return DP_SAVE_RESULT_SUCCESS;
    case DP_PROJECT_CANVAS_SAVE_ERROR_OPEN_SNAPSHOT:
        return DP_SAVE_RESULT_OPEN_ERROR;
    case DP_PROJECT_OPEN_ERROR_HEADER_MISMATCH:
    case DP_PROJECT_SNAPSHOT_CANVAS_ERROR_NOT_READY:
        return DP_SAVE_RESULT_INTERNAL_ERROR;
    default:
        if (DP_PROJECT_ERROR_IN(result, DP_PROJECT_OPEN_ERROR)) {
            return DP_SAVE_RESULT_OPEN_ERROR;
        }
        else {
            return DP_SAVE_RESULT_WRITE_ERROR;
        }
    }
}

static DP_SaveResult save_psd(DP_SaveContext *sc, DP_CanvasState *cs)
{
    return DP_save_psd(cs, sc->in.path, sc->in.dc);
}


static DP_SaveResult
save_layered_image(DP_SaveContext *sc,
                   DP_SaveResult (*save_fn)(DP_SaveContext *, DP_CanvasState *))
{
    DP_CanvasState *cs = crop_mask_canvas(sc);
    if (!cs) {
        return DP_SAVE_RESULT_FLATTEN_ERROR;
    }

    DP_SaveResult result = save_fn(sc, cs);
    DP_canvas_state_decref(cs);
    return result;
}


static DP_SaveResult save(DP_SaveContext *sc)
{
    switch (sc->in.type) {
    case DP_SAVE_IMAGE_ORA:
        return save_layered_image(sc, save_ora);
    case DP_SAVE_IMAGE_PNG:
        return save_flat_image(sc, save_png);
    case DP_SAVE_IMAGE_JPEG:
        return save_flat_image(sc, save_jpeg);
    case DP_SAVE_IMAGE_WEBP:
        return save_flat_image(sc, save_webp);
    case DP_SAVE_IMAGE_QOI:
        return save_flat_image(sc, save_qoi);
    case DP_SAVE_IMAGE_PSD:
        return save_layered_image(sc, save_psd);
    case DP_SAVE_IMAGE_PROJECT_CANVAS:
        return save_layered_image(sc, save_project_canvas);
    case DP_SAVE_IMAGE_PROJECT:
        DP_error_set("Programming error: can't DP_save dppr file");
        return DP_SAVE_RESULT_BAD_ARGUMENTS;
    default:
        DP_error_set("Unknown save format");
        return DP_SAVE_RESULT_UNKNOWN_FORMAT;
    }
}

bool DP_save_canvas(DP_SaveContext *sc)
{
    if (sc && sc->in.cs && sc->in.path) {
        DP_PERF_BEGIN_DETAIL(fn, "image", "path=%s", sc->in.path);
        DP_SaveResult result = save(sc);
        DP_PERF_END(fn);
        sc->out.result = result;
        return result == DP_SAVE_RESULT_SUCCESS;
    }
    else {
        return DP_SAVE_RESULT_BAD_ARGUMENTS;
    }
}


#if defined(_WIN32)
#    define PREFERRED_PATH_SEPARATOR "\\"
#    define POSSIBLE_PATH_SEPARATORS "\\/"
#elif defined(__EMSCRIPTEN__) || defined(__APPLE__) || defined(__linux__) \
    || defined(__FreeBSD__) || defined(__HAIKU__)
#    define PREFERRED_PATH_SEPARATOR "/"
#    define POSSIBLE_PATH_SEPARATORS "/"
#else
#    error "unknown platform"
#endif

static const char *get_path_separator(const char *path)
{
    size_t len = strlen(path);
    char last = len > 0 ? path[len - 1] : '\0';
    size_t possible_path_separators_len = strlen(POSSIBLE_PATH_SEPARATORS);
    for (size_t i = 0; i < possible_path_separators_len; ++i) {
        if (last == POSSIBLE_PATH_SEPARATORS[i]) {
            return "";
        }
    }
    return PREFERRED_PATH_SEPARATOR;
}

struct DP_SaveFrameContext {
    DP_CanvasState *cs;
    DP_DrawContext *dc;
    DP_ViewModeBuffer *vmbs;
    DP_Rect *crop;
    int width;
    int height;
    int interpolation;
    int frame_count;
    const char *path;
    const char *separator;
    DP_SaveProgressFn progress_fn;
    void *user;
    DP_ZipWriter *zw;
    DP_Mutex *mutex;
    DP_Atomic result;
    int frames_done;
};

struct DP_SaveFrameJobParams {
    struct DP_SaveFrameContext *c;
    int count;
    int frames[];
};

static void set_error_result(DP_Atomic *in_out_result, DP_SaveResult result)
{
    if (result != DP_SAVE_RESULT_SUCCESS) {
        DP_atomic_compare_exchange(in_out_result, DP_SAVE_RESULT_SUCCESS,
                                   (int)result);
    }
}

static void save_frame_set_error_result(struct DP_SaveFrameContext *c,
                                        DP_SaveResult result)
{
    set_error_result(&c->result, result);
}

static DP_Image *generate_frame_image(DP_CanvasState *cs, DP_DrawContext *dc,
                                      DP_Rect *crop, int width, int height,
                                      int interpolation, DP_ViewModeBuffer *vmb,
                                      int frame_index, DP_Mutex *mutex_or_null)
{
    DP_ViewModeFilter vmf =
        DP_view_mode_filter_make_frame_render(vmb, cs, frame_index);
    DP_Image *img = DP_canvas_state_to_flat_image(
        cs, DP_FLAT_IMAGE_RENDER_FLAGS, crop, &vmf);
    if (!img) {
        DP_warn("Flatten frame %d: %s", frame_index, DP_error());
        return NULL;
    }

    int input_width = DP_image_width(img);
    int input_height = DP_image_height(img);
    if (input_width == width && input_height == height) {
        return img;
    }
    else {
        if (mutex_or_null) {
            DP_MUTEX_MUST_LOCK(mutex_or_null);
        }
        DP_Image *scaled_img =
            DP_image_scale(img, dc, width, height, interpolation);
        if (mutex_or_null) {
            DP_MUTEX_MUST_UNLOCK(mutex_or_null);
        }
        DP_image_free(img);
        if (scaled_img) {
            return scaled_img;
        }
        else {
            DP_warn("Scale frame %d: %s", frame_index, DP_error());
            return NULL;
        }
    }
}

static unsigned char *generate_frame_png(struct DP_SaveFrameContext *c,
                                         DP_ViewModeBuffer *vmb,
                                         int frame_index, size_t *out_size)
{
    DP_Image *img =
        generate_frame_image(c->cs, c->dc, c->crop, c->width, c->height,
                             c->interpolation, vmb, frame_index, c->mutex);
    if (!img) {
        save_frame_set_error_result(c, DP_SAVE_RESULT_FLATTEN_ERROR);
        return NULL;
    }

    DP_Output *output = DP_mem_output_new(64, true);
    bool ok = DP_image_write_png(img, output);
    DP_image_free(img);
    if (!ok) {
        DP_output_free_discard(output);
        DP_warn("Write PNG %d: %s", frame_index, DP_error());
        save_frame_set_error_result(c, DP_SAVE_RESULT_FLATTEN_ERROR);
        return NULL;
    }

    void *buffer = DP_output_buffer(output);
    size_t size = DP_output_buffer_size(output);
    DP_output_free_on_close_set(output, false);
    DP_output_free(output);

    if (!buffer || size == 0) {
        DP_warn("Output %d is null", frame_index);
        save_frame_set_error_result(c, DP_SAVE_RESULT_FLATTEN_ERROR);
        return NULL;
    }

    *out_size = size;
    return buffer;
}

static char *format_frame_path(struct DP_SaveFrameContext *c, int frame_index)
{
    if (c->zw) {
        return DP_format("frame-%03d.png", frame_index + 1);
    }
    else {
        return DP_format("%s%sframe-%03d.png", c->path, c->separator,
                         frame_index + 1);
    }
}

static void write_frame_to_zip(struct DP_SaveFrameContext *c, int frame_index,
                               unsigned char *buffer, size_t size)
{
    DP_ZipWriter *zw = c->zw;
    char *path = format_frame_path(c, frame_index);
    bool ok = DP_zip_writer_add_file(zw, path, buffer, size, false, true);
    DP_free(path);
    if (!ok) {
        DP_warn("Error zipping frame %d: %s", frame_index, DP_error());
        save_frame_set_error_result(c, DP_SAVE_RESULT_WRITE_ERROR);
    }
}

static DP_SaveResult save_frame_image_free(DP_Image *img, const char *path)
{
    DP_Output *output = DP_file_output_new_from_path(path);
    if (!output) {
        DP_image_free(img);
        return DP_SAVE_RESULT_OPEN_ERROR;
    }

    bool write_ok = DP_image_write_png(img, output);
    DP_image_free(img);
    if (!write_ok) {
        DP_output_free_discard(output);
        return DP_SAVE_RESULT_WRITE_ERROR;
    }

    if (!DP_output_free(output)) {
        return DP_SAVE_RESULT_WRITE_ERROR;
    }

    return DP_SAVE_RESULT_SUCCESS;
}

static char *save_frame(struct DP_SaveFrameContext *c, DP_ViewModeBuffer *vmb,
                        int frame_index)
{
    DP_Image *img =
        generate_frame_image(c->cs, c->dc, c->crop, c->width, c->height,
                             c->interpolation, vmb, frame_index, c->mutex);
    if (!img) {
        save_frame_set_error_result(c, DP_SAVE_RESULT_FLATTEN_ERROR);
        return NULL;
    }

    char *path = format_frame_path(c, frame_index);
    DP_SaveResult result = save_frame_image_free(img, path);
    if (result != DP_SAVE_RESULT_SUCCESS) {
        save_frame_set_error_result(c, result);
        DP_free(path);
        return NULL;
    }

    return path;
}

static void copy_frame(struct DP_SaveFrameContext *c, char *source_path,
                       int frame_index)
{
    char *target_path = format_frame_path(c, frame_index);
    if (!DP_file_copy(source_path, target_path)) {
        DP_warn("Error copying frame from '%s' to '%s': %s", source_path,
                target_path, DP_error());
        save_frame_set_error_result(c, DP_SAVE_RESULT_WRITE_ERROR);
    }
    DP_free(target_path);
}

static void report_progress(int *frames_done, int frame_count,
                            DP_Atomic *result, DP_Mutex *mutex,
                            DP_SaveProgressFn progress_fn, void *user)
{
    if (progress_fn && DP_atomic_get(result) == DP_SAVE_RESULT_SUCCESS) {
        DP_MUTEX_MUST_LOCK(mutex);
        int done = ++*frames_done;
        bool keep_going = progress_fn(
            user, DP_int_to_double(done) / DP_int_to_double(frame_count));
        DP_MUTEX_MUST_UNLOCK(mutex);
        if (!keep_going) {
            set_error_result(result, DP_SAVE_RESULT_CANCEL);
        }
    }
}

static void save_frame_report_progress(struct DP_SaveFrameContext *c)
{
    report_progress(&c->frames_done, c->frame_count, &c->result, c->mutex,
                    c->progress_fn, c->user);
}

static void save_frame_job(void *element, int thread_index)
{
    struct DP_SaveFrameJobParams *params =
        *(struct DP_SaveFrameJobParams **)element;
    struct DP_SaveFrameContext *c = params->c;
    if (DP_atomic_get(&c->result) == DP_SAVE_RESULT_SUCCESS) {
        DP_ViewModeBuffer *vmb = &c->vmbs[thread_index];
        int first_frame = params->frames[0];
        if (c->zw) {
            size_t size;
            void *buffer = generate_frame_png(c, vmb, first_frame, &size);
            if (buffer) {
                int count = params->count;
                for (int i = 0; i < count; ++i) {
                    if (DP_atomic_get(&c->result) == DP_SAVE_RESULT_SUCCESS) {
                        void *frame_buffer;
                        if (i == count - 1) {
                            frame_buffer = buffer;
                            buffer = NULL;
                        }
                        else {
                            frame_buffer = DP_malloc(size);
                            memcpy(frame_buffer, buffer, size);
                        }
                        write_frame_to_zip(c, params->frames[i], frame_buffer,
                                           size);
                        save_frame_report_progress(c);
                    }
                }
                DP_free(buffer);
            }
        }
        else {
            // Render and save the first frame given.
            char *path = save_frame(c, vmb, first_frame);
            save_frame_report_progress(c);
            if (path) {
                // Subsequent frames are the same, so just copy the files.
                int count = params->count;
                for (int i = 1; i < count; ++i) {
                    if (DP_atomic_get(&c->result) == DP_SAVE_RESULT_SUCCESS) {
                        copy_frame(c, path, params->frames[i]);
                        save_frame_report_progress(c);
                    }
                }
                DP_free(path);
            }
        }
    }
    DP_free(params);
}

static DP_SaveResult
save_animation_frames(DP_CanvasState *cs, DP_DrawContext *dc, const char *path,
                      DP_SaveProgressFn progress_fn, void *user, DP_Rect *crop,
                      int width, int height, int interpolation,
                      const int *frame_indexes, int frame_index_count, bool zip)
{
    DP_ZipWriter *zw;
    if (zip) {
        zw = DP_zip_writer_new(path);
        if (!zw) {
            return DP_SAVE_RESULT_OPEN_ERROR;
        }
    }
    else {
        zw = NULL;
    }

    DP_Mutex *mutex = DP_mutex_new();
    if (!mutex) {
        DP_zip_writer_free_abort(zw);
        return DP_SAVE_RESULT_INTERNAL_ERROR;
    }

    DP_Worker *worker = DP_worker_new(DP_int_to_size(frame_index_count),
                                      sizeof(struct DP_SaveFrameJobParams *),
                                      DP_worker_cpu_count(128), save_frame_job);
    if (!worker) {
        DP_mutex_free(mutex);
        DP_zip_writer_free_abort(zw);
        return DP_SAVE_RESULT_INTERNAL_ERROR;
    }

    int thread_count = DP_worker_thread_count(worker);
    struct DP_SaveFrameContext c = {
        cs,
        dc,
        DP_malloc(sizeof(*c.vmbs) * DP_int_to_size(thread_count)),
        crop,
        width,
        height,
        interpolation,
        frame_index_count,
        path,
        get_path_separator(path),
        progress_fn,
        user,
        zw,
        mutex,
        DP_ATOMIC_INIT(DP_SAVE_RESULT_SUCCESS),
        0,
    };

    for (int i = 0; i < thread_count; ++i) {
        DP_view_mode_buffer_init(&c.vmbs[i]);
    }

    int *frames =
        DP_memdup(frame_indexes,
                  sizeof(*frame_indexes) * DP_int_to_size(frame_index_count));

    int frames_left = frame_index_count;
    while (frames_left != 0) {
        // Collect same frames into a single job by swapping them to the front.
        int first_frame = frames[0];
        int count = 1;
        for (int i = 1; i < frames_left; ++i) {
            int frame = frames[i];
            if (DP_canvas_state_same_frame(cs, first_frame, frame)) {
                frames[i] = frames[count];
                frames[count] = frame;
                ++count;
            }
        }

        size_t scount = DP_int_to_size(count);
        size_t size = scount * sizeof(*frames);
        struct DP_SaveFrameJobParams *params = DP_malloc(
            DP_FLEX_SIZEOF(struct DP_SaveFrameJobParams, frames, scount));
        params->c = &c;
        params->count = count;
        memcpy(params->frames, frames, size);
        DP_worker_push(worker, &params);

        frames_left -= count;
        memmove(frames, frames + count,
                DP_int_to_size(frames_left) * sizeof(*frames));
    }

    DP_free(frames);
    DP_worker_free_join(worker);
    DP_mutex_free(mutex);

    for (int i = 0; i < thread_count; ++i) {
        DP_view_mode_buffer_dispose(&c.vmbs[i]);
    }
    DP_free(c.vmbs);

    DP_SaveResult result = (DP_SaveResult)DP_atomic_get(&c.result);
    if (zw) {
        if (result == DP_SAVE_RESULT_SUCCESS) {
            if (!DP_zip_writer_free_finish(zw)) {
                result = DP_SAVE_RESULT_WRITE_ERROR;
            }
        }
        else {
            DP_zip_writer_free_abort(zw);
        }
    }
    return result;
}

DP_SaveResult DP_save_animation_frames(
    DP_CanvasState *cs, DP_DrawContext *dc, const char *path, DP_Rect *crop,
    int width, int height, int interpolation, const int *frame_indexes,
    int frame_index_count, DP_SaveProgressFn progress_fn, void *user)
{
    if (cs && path && width > 0 && height > 0 && frame_indexes
        && frame_index_count > 0) {
        DP_PERF_BEGIN_DETAIL(fn, "animation_frames",
                             "frame_index_count=%d,path=%s", frame_index_count,
                             path);
        DP_SaveResult result = save_animation_frames(
            cs, dc, path, progress_fn, user, crop, width, height, interpolation,
            frame_indexes, frame_index_count, false);
        DP_PERF_END(fn);
        return result;
    }
    else {
        return DP_SAVE_RESULT_BAD_ARGUMENTS;
    }
}

DP_SaveResult DP_save_animation_zip(DP_CanvasState *cs, DP_DrawContext *dc,
                                    const char *path, DP_Rect *crop, int width,
                                    int height, int interpolation,
                                    const int *frame_indexes,
                                    int frame_index_count,
                                    DP_SaveProgressFn progress_fn, void *user)
{
    if (cs && path && width > 0 && height > 0 && frame_indexes
        && frame_index_count > 0) {
        DP_PERF_BEGIN_DETAIL(fn, "animation_zip",
                             "frame_index_count=%d,path=%s", frame_index_count,
                             path);
        DP_SaveResult result = save_animation_frames(
            cs, dc, path, progress_fn, user, crop, width, height, interpolation,
            frame_indexes, frame_index_count, true);
        DP_PERF_END(fn);
        return result;
    }
    else {
        return DP_SAVE_RESULT_BAD_ARGUMENTS;
    }
}


struct DP_WriteSpritesheetContext {
    DP_CanvasState *cs;
    DP_DrawContext *dc;
    DP_ViewModeBuffer *vmbs;
    DP_Rect *crop;
    int width;
    int height;
    int interpolation;
    int frame_count;
    int cols;
    int rows;
    DP_SaveProgressFn progress_fn;
    void *user;
    DP_Mutex *mutex;
    DP_Image *sheet;
    DP_Atomic result;
    int frames_done;
};

struct DP_WriteSpritesheetJobParams {
    struct DP_WriteSpritesheetContext *c;
    int count;
    int frames[];
};

static void
write_spritesheet_report_progress(struct DP_WriteSpritesheetContext *c)
{
    report_progress(&c->frames_done, c->frame_count, &c->result, c->mutex,
                    c->progress_fn, c->user);
}

static void
write_spritesheet_set_error_result(struct DP_WriteSpritesheetContext *c,
                                   DP_SaveResult result)
{
    set_error_result(&c->result, result);
}

static DP_Pixel8 *
prepare_spritesheet_write(struct DP_WriteSpritesheetContext *c, int frame_index,
                          int *out_width, int *out_height, int *out_sheet_width)
{
    int width = c->width;
    int height = c->height;
    int cols = c->cols;
    int col0 = frame_index % cols;
    int row0 = frame_index / cols;
    int sheet_width = DP_image_width(c->sheet);
    *out_width = width;
    *out_height = height;
    *out_sheet_width = sheet_width;
    return DP_image_pixels(c->sheet) + (row0 * sheet_width * height)
         + (col0 * width);
}

static void write_spritesheet_frame(struct DP_WriteSpritesheetContext *c,
                                    DP_Image *img, int frame_index)
{
    int width, height, sheet_width;
    DP_Pixel8 *dst = prepare_spritesheet_write(c, frame_index, &width, &height,
                                               &sheet_width);
    const DP_Pixel8 *src = DP_image_pixels(img);
    size_t stride = DP_int_to_size(width) * sizeof(*src);
    for (int y = 0; y < height; ++y) {
        memcpy(dst, src, stride);
        src += width;
        dst += sheet_width;
    }
}

static void write_spritesheet_background(struct DP_WriteSpritesheetContext *c,
                                         DP_Pixel8 pixel, int frame_index)
{
    int width, height, sheet_width;
    DP_Pixel8 *dst = prepare_spritesheet_write(c, frame_index, &width, &height,
                                               &sheet_width);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            dst[x] = pixel;
        }
        dst += sheet_width;
    }
}

static void write_spritesheet_job(void *element, int thread_index)
{
    struct DP_WriteSpritesheetJobParams *params =
        *(struct DP_WriteSpritesheetJobParams **)element;
    struct DP_WriteSpritesheetContext *c = params->c;
    if (DP_atomic_get(&c->result) == DP_SAVE_RESULT_SUCCESS) {
        DP_ViewModeBuffer *vmb = &c->vmbs[thread_index];
        DP_Image *img = generate_frame_image(c->cs, c->dc, c->crop, c->width,
                                             c->height, c->interpolation, vmb,
                                             params->frames[0], c->mutex);
        if (img) {
            int count = params->count;
            for (int i = 0; i < count; ++i) {
                write_spritesheet_report_progress(c);
                if (DP_atomic_get(&c->result) == DP_SAVE_RESULT_SUCCESS) {
                    write_spritesheet_frame(c, img, params->frames[i]);
                }
            }
            DP_image_free(img);
        }
        else {
            write_spritesheet_set_error_result(c, DP_SAVE_RESULT_FLATTEN_ERROR);
        }
    }
    DP_free(params);
}

void DP_save_animation_spritesheet_dimensions(int width, int height,
                                              int frame_index_count,
                                              long long *out_cols,
                                              long long *out_rows,
                                              long long *out_sheet_width,
                                              long long *out_sheet_height)
{
    double n = DP_int_to_double(frame_index_count);
    double a = DP_max_double(1.0, ceil(sqrt(n)));
    double b = DP_max_double(1.0, ceil(n / a));

    long long lc, lr;
    if (width <= height) {
        lc = DP_double_to_llong(DP_max_double(a, b));
        lr = DP_double_to_llong(DP_min_double(a, b));
    }
    else {
        lc = DP_double_to_llong(DP_min_double(a, b));
        lr = DP_double_to_llong(DP_max_double(a, b));
    }

    if (out_cols) {
        *out_cols = DP_llong_to_int(lc);
    }
    if (out_rows) {
        *out_rows = DP_llong_to_int(lr);
    }
    if (out_sheet_width) {
        *out_sheet_width = lc * DP_int_to_llong(width);
    }
    if (out_sheet_height) {
        *out_sheet_height = lr * DP_int_to_llong(height);
    }
}

static bool calculate_spritesheet_dimensions(int width, int height,
                                             int frame_index_count,
                                             int *out_cols, int *out_rows,
                                             int *out_sheet_width,
                                             int *out_sheet_height)
{
    long long cols, rows, sheet_width, sheet_height;
    DP_save_animation_spritesheet_dimensions(width, height, frame_index_count,
                                             &cols, &rows, &sheet_width,
                                             &sheet_height);

    if (sheet_width > (long long)INT_MAX || sheet_height > (long long)INT_MAX) {
        return false;
    }

    long long max_dimension =
        DP_int_to_llong(DP_save_image_type_max_dimension(DP_SAVE_IMAGE_PNG));
    if (sheet_width > max_dimension || sheet_height > max_dimension) {
        return false;
    }

    *out_cols = DP_llong_to_int(cols);
    *out_rows = DP_llong_to_int(rows);
    *out_sheet_width = DP_llong_to_int(sheet_width);
    *out_sheet_height = DP_llong_to_int(sheet_height);
    return true;
}

static DP_SaveResult
save_animation_spritesheet(DP_CanvasState *cs, DP_DrawContext *dc,
                           const char *path, DP_SaveProgressFn progress_fn,
                           void *user, DP_Rect *crop, int width, int height,
                           int interpolation, const int *frame_indexes,
                           int frame_index_count)
{
    int cols, rows, sheet_width, sheet_height;
    if (!calculate_spritesheet_dimensions(width, height, frame_index_count,
                                          &cols, &rows, &sheet_width,
                                          &sheet_height)) {
        DP_error_set("Sprite sheet is too large");
        return DP_SAVE_RESULT_BAD_DIMENSIONS;
    }

    DP_Mutex *mutex = DP_mutex_new();
    if (!mutex) {
        return DP_SAVE_RESULT_INTERNAL_ERROR;
    }

    DP_Worker *worker =
        DP_worker_new(DP_int_to_size(frame_index_count),
                      sizeof(struct DP_WriteSpritesheetJobParams *),
                      DP_worker_cpu_count(128), write_spritesheet_job);
    if (!worker) {
        DP_mutex_free(mutex);
        return DP_SAVE_RESULT_INTERNAL_ERROR;
    }

    DP_Image *sheet = DP_image_new(sheet_width, sheet_height);
    int thread_count = DP_worker_thread_count(worker);
    struct DP_WriteSpritesheetContext c = {
        cs,
        dc,
        DP_malloc(sizeof(*c.vmbs) * DP_int_to_size(thread_count)),
        crop,
        width,
        height,
        interpolation,
        frame_index_count,
        cols,
        rows,
        progress_fn,
        user,
        mutex,
        sheet,
        DP_ATOMIC_INIT(DP_SAVE_RESULT_SUCCESS),
        0,
    };

    for (int i = 0; i < thread_count; ++i) {
        DP_view_mode_buffer_init(&c.vmbs[i]);
    }

    int *frames =
        DP_memdup(frame_indexes,
                  sizeof(*frame_indexes) * DP_int_to_size(frame_index_count));

    int frames_left = frame_index_count;
    while (frames_left != 0) {
        // Collect same frames into a single job by swapping them to the front.
        int first_frame = frames[0];
        int count = 1;
        for (int i = 1; i < frames_left; ++i) {
            int frame = frames[i];
            if (DP_canvas_state_same_frame(cs, first_frame, frame)) {
                frames[i] = frames[count];
                frames[count] = frame;
                ++count;
            }
        }

        size_t scount = DP_int_to_size(count);
        size_t size = scount * sizeof(*frames);
        struct DP_WriteSpritesheetJobParams *params = DP_malloc(DP_FLEX_SIZEOF(
            struct DP_WriteSpritesheetJobParams, frames, scount));
        params->c = &c;
        params->count = count;
        memcpy(params->frames, frames, size);
        DP_worker_push(worker, &params);

        frames_left -= count;
        memmove(frames, frames + count,
                DP_int_to_size(frames_left) * sizeof(*frames));
    }

    DP_free(frames);

    // Fill the blank slots with the background color if we got either one.
    int slots_available = cols * rows;
    if (slots_available > frame_index_count) {
        DP_Pixel8 background_pixel = get_background_pixel(cs);
        if (background_pixel.a != 0) {
            for (int i = frame_index_count; i < slots_available; ++i) {
                write_spritesheet_background(&c, background_pixel, i);
            }
        }
    }

    DP_worker_free_join(worker);
    DP_mutex_free(mutex);

    for (int i = 0; i < thread_count; ++i) {
        DP_view_mode_buffer_dispose(&c.vmbs[i]);
    }
    DP_free(c.vmbs);

    DP_SaveResult worker_result = (DP_SaveResult)DP_atomic_get(&c.result);
    if (worker_result != DP_SAVE_RESULT_SUCCESS) {
        DP_free(sheet);
        return worker_result;
    }

    return save_frame_image_free(sheet, path);
}

DP_SaveResult DP_save_animation_spritesheet(
    DP_CanvasState *cs, DP_DrawContext *dc, const char *path, DP_Rect *crop,
    int width, int height, int interpolation, const int *frame_indexes,
    int frame_index_count, DP_SaveProgressFn progress_fn, void *user)
{
    if (cs && path && width > 0 && height > 0 && frame_indexes
        && frame_index_count > 0) {
        DP_PERF_BEGIN_DETAIL(fn, "animation_spritesheet",
                             "frame_index_count=%d,path=%s", frame_index_count,
                             path);
        DP_SaveResult result = save_animation_spritesheet(
            cs, dc, path, progress_fn, user, crop, width, height, interpolation,
            frame_indexes, frame_index_count);
        DP_PERF_END(fn);
        return result;
    }
    else {
        return DP_SAVE_RESULT_BAD_ARGUMENTS;
    }
}
