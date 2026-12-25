// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DPIMPEX_SAVE_H
#define DPIMPEX_SAVE_H
#include <dpcommon/common.h>
#include <dpengine/save_enums.h>

typedef struct DP_Annotation DP_Annotation;
typedef struct DP_CanvasState DP_CanvasState;
typedef struct DP_DrawContext DP_DrawContext;
typedef struct DP_Image DP_Image;
typedef struct DP_Rect DP_Rect;
typedef struct DP_ViewModeFilter DP_ViewModeFilter;


typedef bool (*DP_SaveBakeAnnotationFn)(void *user, DP_Annotation *a,
                                        unsigned char *out);

typedef struct DP_SaveContextIn {
    DP_CanvasState *cs;
    DP_DrawContext *dc;
    DP_SaveImageType type;
    int mask_selection_id;
    const char *path;
    DP_Rect *crop_or_null;
    const DP_ViewModeFilter *vmf_or_null;
    DP_SaveBakeAnnotationFn bake_annotation;
    void *user;
} DP_SaveContextIn;

typedef struct DP_SaveContextOut {
    DP_SaveResult result;
} DP_SaveContextOut;

typedef struct DP_SaveContext {
    DP_SaveContextIn in;
    DP_SaveContextOut out;
} DP_SaveContext;

typedef struct DP_SaveFormat {
    DP_SaveImageType type;
    const char *title;
    const char **extensions; // Terminated by a NULL element.
} DP_SaveFormat;

// Returns supported formats for saving, terminated by a {DP_SAVE_IMAGE_UNKNOWN,
// NULL, NULL} element.
const DP_SaveFormat *DP_save_supported_formats(void);


DP_SaveImageType DP_save_image_type_guess(const char *path);

const char *DP_save_image_type_name(DP_SaveImageType type);

int DP_save_image_type_max_dimension(DP_SaveImageType type);

// Calls DP_error_set with an appropriate error message if out of bounds.
bool DP_save_check_width_height(int width, int height, int max_dimension);
bool DP_save_check_dimensions(DP_CanvasState *cs, int max_dimension);
bool DP_save_check_type_dimensions(DP_CanvasState *cs, DP_SaveImageType type);

bool DP_save_image_type_is_flat_image(DP_SaveImageType type);


// Does not increment the canvas state refcount or take ownership of the path.
DP_SaveContext DP_save_context_make(DP_CanvasState *cs, DP_DrawContext *dc,
                                    DP_SaveImageType type, const char *path);

DP_SaveContext DP_save_flatten_context_make(DP_CanvasState *cs,
                                            DP_DrawContext *dc);

DP_Image *DP_save_flatten(DP_SaveContext *sc, bool include_background);

bool DP_save_canvas(DP_SaveContext *sc);


typedef bool (*DP_SaveProgressFn)(void *user, double progress);

DP_SaveResult DP_save_animation_frames(
    DP_CanvasState *cs, DP_DrawContext *dc, const char *path, DP_Rect *crop,
    int width, int height, int interpolation, const int *frame_indexes,
    int frame_index_count, DP_SaveProgressFn progress_fn, void *user);

DP_SaveResult DP_save_animation_zip(DP_CanvasState *cs, DP_DrawContext *dc,
                                    const char *path, DP_Rect *crop, int width,
                                    int height, int interpolation,
                                    const int *frame_indexes,
                                    int frame_index_count,
                                    DP_SaveProgressFn progress_fn, void *user);

void DP_save_animation_spritesheet_dimensions(int width, int height,
                                              int frame_index_count,
                                              long long *out_cols,
                                              long long *out_rows,
                                              long long *out_sheet_width,
                                              long long *out_sheet_height);

DP_SaveResult DP_save_animation_spritesheet(
    DP_CanvasState *cs, DP_DrawContext *dc, const char *path, DP_Rect *crop,
    int width, int height, int interpolation, const int *frame_indexes,
    int frame_index_count, DP_SaveProgressFn progress_fn, void *user);


#endif
