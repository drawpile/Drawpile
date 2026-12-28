// SPDX-License-Identifier: GPL-3.0-or-later
// Install before WASM. Count submitted GL work without readbacks, gl.finish
// or retaining any additional texture handles. Byte estimates exclude the
// browser compositor, driver padding and staging copies.
export function profileWebGL({ period = 31, split = false, alpha } = {}) {
  // Hold the WASM, scene and workload fixed while isolating presentation.
  if (alpha != null) {
    const get = HTMLCanvasElement.prototype.getContext;
    HTMLCanvasElement.prototype.getContext = function(type, options) {
      return get.call(this, type, type === "webgl2" ? {...options, alpha} : options);
    };
  }
  const proto = WebGL2RenderingContext.prototype;
  const totals = { allocations: {}, uploads: {}, calls: {}, allocated: 0,
    live: 0, peak: 0, uploaded: 0, draws: 0, instances: 0, blitPixels: 0,
    unchangedUploads: 0, smallUploads: 0 };
  const textures = new WeakMap(), states = new WeakMap();
  const times = [], timings = [];
  let frames = 0, start, bound, encoded;
  const commands = [];
  window.drawpileCommandPhase = phase => {
    if (phase === 0) frames++;
    if (frames % period) return;
    const now = performance.now();
    if (phase === 0) start = now;
    if (phase === 1) bound = now;
    if (phase === 2) encoded = now;
    if (phase === 3) commands.push({bind: bound - start, encode: encoded - bound,
      submit: now - encoded, total: now - start});
  };
  function begin(gl, s) {
    const ext = s.timer;
    if (!ext || s.frame) return;
    s.frame = true;
    // A prime interval avoids locking to the 100/300 ms writer clock.
    // Only read available results and discard disjoint samples.
    if (++s.frames % period) return;
    if (s.pending) {
      if (!gl.getQueryParameter(s.pending, gl.QUERY_RESULT_AVAILABLE)) return;
      if (!gl.getParameter(ext.GPU_DISJOINT_EXT)) {
        const ms = gl.getQueryParameter(s.pending, gl.QUERY_RESULT) / 1e6;
        if (s.previous.phase === "full") times.push(ms);
        timings.push({...s.previous, ms});
      }
      gl.deleteQuery(s.pending);
      s.pending = null;
    }
    s.active = gl.createQuery();
    if (s.active) {
      s.start = performance.now();
      // Rotate over seven samples so a three-phase probe doesn't align
      // each phase with the same part of a six-frame writer tick.
      s.phase = split ? ["full", "draw", "blit", "full", "blit", "draw", "full"][s.frames / period % 7] : "full";
      if (s.phase !== "blit") gl.beginQuery(ext.TIME_ELAPSED_EXT, s.active);
    }
  }
  const count = (obj, name) => obj[name] = (obj[name] ?? 0) + 1;
  function wrap(name, record) {
    const fn = proto[name];
    proto[name] = function(...args) {
      count(totals.calls, name);
      let state = states.get(this);
      if (!state) {
        totals.context = this.getContextAttributes();
        const timer = this.getExtension("EXT_disjoint_timer_query_webgl2");
        totals.timer = !!timer;
        states.set(this, state = { unit: this.TEXTURE0, bound: new Map(), timer, frames: 0 });
      }
      if (name === "drawArraysInstanced") begin(this, state);
      if (name === "blitFramebuffer" && state.active) {
        if (state.phase === "draw") this.endQuery(state.timer.TIME_ELAPSED_EXT);
        if (state.phase === "blit") this.beginQuery(state.timer.TIME_ELAPSED_EXT, state.active);
      }
      const value = fn.apply(this, args);
      if (name === "blitFramebuffer") {
        const bytes = totals.uploaded - (state.lastBytes ?? 0);
        if (!bytes) totals.unchangedUploads++;
        else if (bytes <= 4096) totals.smallUploads++;
        state.lastBytes = totals.uploaded;
        state.frame = false;
        if (state.active) {
          if (state.phase !== "draw") this.endQuery(state.timer.TIME_ELAPSED_EXT);
          state.previous = {phase: state.phase, start: performance.timeOrigin + state.start,
            submitMs: performance.now() - state.start};
          state.pending = state.active;
          state.active = null;
        }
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
  wrap("deleteTexture", (s, texture) => {
    totals.live -= textures.get(texture)?.bytes ?? 0;
    textures.delete(texture);
    for (const [unit, bound] of s.bound) {
      if (bound === texture) s.bound.delete(unit);
    }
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
  window.glProfile = () => ({...totals, drawToBlitMs: times.splice(0),
    timings: timings.splice(0), commands: commands.splice(0)});
}
