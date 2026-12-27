// SPDX-License-Identifier: GPL-3.0-or-later
// Install before WASM. Count submitted GL work without readbacks, gl.finish
// or retaining any additional texture handles. Byte estimates exclude the
// browser compositor, driver padding and staging copies.
export function profileWebGL() {
  const proto = WebGL2RenderingContext.prototype;
  const totals = { allocations: {}, uploads: {}, calls: {}, allocated: 0,
    live: 0, peak: 0, uploaded: 0, draws: 0, instances: 0, blitPixels: 0 };
  const textures = new WeakMap(), states = new WeakMap();
  const count = (obj, name) => obj[name] = (obj[name] ?? 0) + 1;
  function wrap(name, record) {
    const fn = proto[name];
    proto[name] = function(...args) {
      const value = fn.apply(this, args);
      count(totals.calls, name);
      let state = states.get(this);
      if (!state) {
        totals.context = this.getContextAttributes();
        states.set(this, state = { unit: this.TEXTURE0, bound: new Map() });
      }
      record?.(state, ...args);
      return value;
    };
  }
  wrap("activeTexture", (s, unit) => s.unit = unit);
  wrap("bindTexture", (s, target, texture) => {
    if (target === 0x0de1) s.bound.set(s.unit, texture);
  });
  wrap("texStorage2D", (s, target, levels, format, w, h) => {
    const texture = s.bound.get(s.unit);
    const bpp = ({33321: 1, 34836: 16, 36208: 16, 36226: 16, 33189: 2})[format] ?? 4;
    const key = w + "x" + h + "/" + format;
    count(totals.allocations, key);
    const bytes = w * h * bpp;
    totals.allocated += bytes;
    if (texture) {
      textures.set(texture, {bytes, bpp, key});
      totals.live += bytes;
      totals.peak = Math.max(totals.peak, totals.live);
    }
  });
  wrap("deleteTexture", (_, texture) => {
    totals.live -= textures.get(texture)?.bytes ?? 0;
    textures.delete(texture);
  });
  wrap("texSubImage2D", (s, target, level, x, y, w, h) => {
    const t = textures.get(s.bound.get(s.unit));
    if (typeof h !== "number") return;
    totals.uploaded += w * h * (t?.bpp ?? 4);
    const shape = (t?.key ?? "?") + (w === h ? "/" + w : "/rect");
    count(totals.uploads, shape);
  });
  wrap("blitFramebuffer", (_, x, y, x2, y2) => totals.blitPixels += Math.abs((x2-x)*(y2-y)));
  wrap("drawArraysInstanced", (_, mode, first, n, instances) => {
    totals.draws++;
    totals.instances += instances;
  });
  for (const op of ["drawArrays","drawElements","drawElementsInstanced","texImage2D",
    "useProgram","bufferSubData","clear","flush","finish","readPixels"]) wrap(op);
  window.glProfile = totals;
}
