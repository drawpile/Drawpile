# GPUI Web renderer

This directory contains the library sources and Apache 2.0 license from
`gpui_renderer_wgpu` 0.3.0, published by the GPUI project at
[531fd5df](https://github.com/zed-industries/gpui/tree/531fd5df2f7fb9c6f8406f885c5254dfa5755ba9/crates/gpui_renderer_wgpu).
The published crate has SHA-256
`4e18c61ed6fc8c58788a14d847138a601f80e35298c7a51c03e5063624ab1a60`.

Drawpile Web modifies the manifest, `src/wgpu_context.rs` and
`src/wgpu_renderer.rs`. The first browser window prepares its pipelines
asynchronously on its own device. The host supplies the
`window.drawpilePipeline(name)` scheduling hook in `src/web/index.html`.
The synchronous path remains available for surface recovery and configuration
changes. The Web build skips the unused video surface pipeline.

The workspace pins this fork through Cargo’s registry patch mechanism.
When updating GPUI, compare with the published library sources, review the
matching surface settings in `gpui_platform_web`, update the source audit,
and run the renderer and live join tests.
