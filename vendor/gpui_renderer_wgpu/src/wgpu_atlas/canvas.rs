// SPDX-License-Identifier: Apache-2.0
// Drawpile Web. A canvas block owns one atlas key for its lifetime. The
// current RenderImage always has all pixels for eviction and device recovery.
use super::*;
use gpui::{ImageId, Pixels, RenderImage, Window};
use std::{cell::Cell, rc::Rc};

type Update = (Arc<RenderImage>, Arc<RenderImage>);
thread_local! {
    // GPUI's Window::paint_image calls PlatformAtlas synchronously. Supply the
    // previous pixels only for this call, never across frames or windows.
    static UPDATE: Cell<Option<Update>> = const { Cell::new(None) };
}

pub(super) fn take_update(id: ImageId) -> Option<Update> {
    UPDATE.take().filter(|(_, next)| next.id == id)
}

#[derive(Clone)]
pub struct CanvasImage {
    current: Arc<RenderImage>,
    painted: Rc<Cell<Option<Arc<RenderImage>>>>,
}

impl CanvasImage {
    pub fn new(image: RenderImage) -> Self {
        Self {
            current: Arc::new(image),
            painted: Rc::default(),
        }
    }

    pub fn bytes(&self) -> &[u8] {
        self.current.as_bytes(0).unwrap()
    }

    pub fn replace(&mut self, mut image: RenderImage) {
        assert_eq!(image.size(0), self.current.size(0));
        image.id = self.current.id;
        self.current = Arc::new(image);
    }

    pub fn remove(self, window: &mut Window) {
        let _ = window.drop_image(self.current);
    }

    pub fn paint(
        &self,
        window: &mut Window,
        bounds: Bounds<Pixels>,
        padded: Bounds<Pixels>,
    ) -> Result<()> {
        let previous = self.painted.take();
        let changed = previous
            .as_ref()
            .is_some_and(|old| !Arc::ptr_eq(old, &self.current));
        if changed {
            UPDATE.set(Some((
                previous.as_ref().unwrap().clone(),
                self.current.clone(),
            )));
        }
        let result = window.paint_image(
            bounds,
            padded,
            Default::default(),
            self.current.clone(),
            0,
            false,
        );
        if UPDATE.take().is_some() || result.is_err() {
            // The paint was clipped before reaching the atlas.
            self.painted.set(previous);
        } else {
            self.painted.set(Some(self.current.clone()));
        }
        result
    }
}

impl WgpuAtlasTextures {
    pub(super) fn patch_canvas(&mut self, tile: AtlasTile, old: &RenderImage, new: &RenderImage) {
        let bounds = tile.bounds;
        let id = tile.texture_id;
        let key = (id, tile.tile_id.0);
        let bytes = new.as_bytes(0).unwrap();
        // More than one paint before submission must include both changes.
        if self.pending_uploads.contains_key(&key) {
            self.upload_texture(id, tile.tile_id, bounds, bytes);
            return;
        }
        let stride = bounds.size.width.0 as usize * 4;
        let mut top = bounds.size.height.0 as usize;
        let (mut bottom, mut left, mut right) = (0, stride, 0);
        for (y, (a, b)) in old
            .as_bytes(0)
            .unwrap()
            .chunks_exact(stride)
            .zip(bytes.chunks_exact(stride))
            .enumerate()
        {
            if a == b {
                continue;
            }
            top = top.min(y);
            bottom = y + 1;
            let differences = || a.chunks_exact(4).zip(b.chunks_exact(4));
            left = left.min(differences().position(|(a, b)| a != b).unwrap());
            right = right.max(differences().rposition(|(a, b)| a != b).unwrap() + 1);
        }
        if top >= bottom {
            return;
        }
        let mut region = bounds;
        region.origin.x.0 += left as i32;
        region.origin.y.0 += top as i32;
        region.size.width.0 = (right - left) as i32;
        region.size.height.0 = (bottom - top) as i32;
        let mut data = Vec::with_capacity((right - left) * (bottom - top) * 4);
        for row in bytes[top * stride..bottom * stride].chunks_exact(stride) {
            data.extend_from_slice(&row[left * 4..right * 4]);
        }
        if self.storage.get(id).unwrap().format == wgpu::TextureFormat::Rgba8Unorm {
            for pixel in data.chunks_exact_mut(4) {
                pixel.swap(0, 2);
            }
        }
        self.pending_uploads.insert(
            key,
            PendingUpload {
                bounds: region,
                data,
            },
        );
    }
}
