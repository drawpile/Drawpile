# GPUI Web renderer

This directory contains the library sources and Apache 2.0 license from
`gpui_renderer_wgpu` 0.3.0, published by the GPUI project at
[531fd5df](https://github.com/zed-industries/gpui/tree/531fd5df2f7fb9c6f8406f885c5254dfa5755ba9/crates/gpui_renderer_wgpu).
The published crate has SHA-256
`4e18c61ed6fc8c58788a14d847138a601f80e35298c7a51c03e5063624ab1a60`.

Drawpile Web modifies the manifest, `src/wgpu_context.rs`,
`src/wgpu_renderer.rs`, `src/wgpu_atlas.rs` and `src/shaders.wgsl`, and
adds `src/wgpu_atlas/canvas.rs`. The first browser window prepares its pipelines
asynchronously on its own device. The host supplies the
`window.drawpilePipeline(name)` scheduling hook in `src/web/index.html`.
The synchronous path remains available for surface recovery and configuration
changes. The Web build skips the unused video surface pipeline.

The Web renderer clears the opaque workspace to #17191e, then follows
GPUI's back-to-front batch order without a depth attachment or opaque
prepass. The quad shader must draw opaque rectangles when depth_scale is
zero. WebGL2 also omits the browser framebuffer's unused depth attachment.
Its instance texture keeps a bounded 256 KiB CPU shadow. The texture and
shadow are recreated together on growth and device recovery.

`CanvasImage` is a single-window, single-frame-index image for the board.
It keeps a stable atlas key and passes the last painted and current pixels
through the synchronous GPUI atlas lookup. An existing slot receives a
bounding rectangle of changed pixels. A missing slot or a second update
before submission gets the full current image. Resizing or clearing a block
removes the old key. Use ordinary GPUI images for unrelated assets.

Use `DRAWPILE_PROFILE_GL=1` with the WebGL2 load test and compare reports
with `node gl-report.mjs results/load-OLD results/load-NEW` from
`test/web-benchmark`. The profiler is injected by Playwright only.

The workspace pins this fork through Cargo’s registry patch mechanism.
When updating GPUI, compare with the published library sources, review the
matching surface settings in `gpui_platform_web`, update the source audit,
and run the renderer and live join tests.
