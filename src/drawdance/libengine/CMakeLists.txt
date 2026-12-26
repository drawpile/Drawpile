# SPDX-License-Identifier: MIT

dp_add_library(dpengine)
dp_target_sources(dpengine
    dpengine/affected_area.c
    dpengine/annotation.c
    dpengine/annotation_list.c
    dpengine/brush.c
    dpengine/brush_engine.c
    dpengine/brush_preview.c
    dpengine/canvas_diff.c
    dpengine/canvas_history.c
    dpengine/canvas_state.c
    dpengine/compress.c
    dpengine/dab_cost.c
    dpengine/document_metadata.c
    dpengine/draw_context.c
    dpengine/dump_reader.c
    dpengine/flood_fill.c
    dpengine/image.c
    dpengine/image_transform.c
    dpengine/key_frame.c
    dpengine/layer_content.c
    dpengine/layer_group.c
    dpengine/layer_list.c
    dpengine/layer_props.c
    dpengine/layer_props_list.c
    dpengine/layer_routes.c
    dpengine/liquify.c
    dpengine/liquify_worker.c
    dpengine/local_state.c
    dpengine/ops.c
    dpengine/paint.c
    dpengine/paint_engine.c
    dpengine/pixels.c
    dpengine/playback.c
    dpengine/player.c
    dpengine/preview.c
    dpengine/project.c
    dpengine/project_worker.c
    dpengine/recorder.c
    dpengine/renderer.c
    dpengine/selection.c
    dpengine/selection_set.c
    dpengine/snapshots.c
    dpengine/stroke_worker.c
    dpengine/text.c
    dpengine/tile.c
    dpengine/tile_iterator.c
    dpengine/timeline.c
    dpengine/track.c
    dpengine/user_cursors.c
    dpengine/view_mode.c
    dpengine/affected_area.h
    dpengine/annotation.h
    dpengine/annotation_list.h
    dpengine/brush.h
    dpengine/brush_engine.h
    dpengine/brush_preview.h
    dpengine/canvas_diff.h
    dpengine/canvas_history.h
    dpengine/canvas_state.h
    dpengine/compress.h
    dpengine/dab_cost.h
    dpengine/document_metadata.h
    dpengine/draw_context.h
    dpengine/dump_reader.h
    dpengine/flood_fill.h
    dpengine/image.h
    dpengine/image_transform.h
    dpengine/key_frame.h
    dpengine/layer_content.h
    dpengine/layer_group.h
    dpengine/layer_list.h
    dpengine/layer_props.h
    dpengine/layer_props_list.h
    dpengine/layer_routes.h
    dpengine/liquify.h
    dpengine/liquify_worker.h
    dpengine/load_enums.h
    dpengine/local_state.h
    dpengine/local_state_action.h
    dpengine/ops.h
    dpengine/paint.h
    dpengine/paint_engine.h
    dpengine/pixels.h
    dpengine/playback.h
    dpengine/player.h
    dpengine/preview.h
    dpengine/project.h
    dpengine/project_worker.h
    dpengine/recorder.h
    dpengine/renderer.h
    dpengine/save_enums.h
    dpengine/selection.h
    dpengine/selection_set.h
    dpengine/snapshots.h
    dpengine/stroke_worker.h
    dpengine/text.h
    dpengine/tile.h
    dpengine/tile_iterator.h
    dpengine/timeline.h
    dpengine/track.h
    dpengine/user_cursors.h
    dpengine/view_mode.h
    dpengine/view_state.h
)

target_include_directories(dpengine PUBLIC ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(dpengine PUBLIC
    mypaint uthash qgrayraster parson dpmsg dpdb dpcommon zstd::libzstd
    ZLIB::ZLIB "Qt${QT_VERSION_MAJOR}::Core"
)

# For selection debugging, (context_id << 8) | selection_id.
# target_compile_definitions(dpengine PRIVATE DP_SELECTION_DEBUG_ID=384)

# For debugging inconsistently transient elements in persistent structures.
if(CMAKE_BUILD_TYPE MATCHES "^[dD][eE][bB][uU][gG]$")
    target_compile_definitions(dpengine PUBLIC DP_PERSISTENCE_DEBUG)
endif()

if(TARGET LIBAV::LIBSWSCALE)
    target_link_libraries(dpengine PUBLIC LIBAV::LIBSWSCALE)
    target_compile_definitions(dpengine PUBLIC DP_LIBSWSCALE=1)
endif()

if(TESTS)
    add_library(dptest_engine INTERFACE)
    target_link_libraries(dptest_engine INTERFACE dptest dpengine)
    add_dptest_targets(engine dptest_engine
        test/handle_annotations.c
        test/handle_layers.c
        test/handle_metadata.c
        test/handle_timeline.c
        test/pixel_blending.c
        test/pixel_conversion.c
        test/project.c
    )
endif()
