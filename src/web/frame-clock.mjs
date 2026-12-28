// SPDX-License-Identifier: GPL-3.0-or-later
// Inlined into the WASM bindings by build.mjs. Keep the browser's global
// rAF (including other scripts, startup and benchmark probes) untouched.
export function createFrameClock() {
  const pending = new Map();
  let lastDraw = -Infinity;
  function cancel(view, id) {
    view.cancelAnimationFrame(id);
    const job = pending.get(id);
    if (job) {
      view.clearTimeout(job.timer);
      pending.delete(id);
    }
  }
  function request(view, callback) {
    const doc = view.document;
    if (doc.hidden || !doc.body?.hasAttribute("data-ready")) {
      return view.requestAnimationFrame(callback);
    }
    // A new Chrome tab can suppress frame callbacks for ~100 ms while
    // pen samples, websocket messages and timers still run. Race only an
    // already requested frame. No heartbeat in idle or background rooms.
    const job = {};
    const ink = doc.body.hasAttribute("data-fast-ink");
    // A burst of raw samples can leave nearly two refresh intervals
    // between draws when rAF stalls. Count time since the last draw
    // instead of starting the whole fallback timeout on the next sample.
    // Faster native refreshes still win. Only a high-rate pen stroke
    // gets the shorter deadline; remote traffic alone stays on rAF.
    const delay = ink ? Math.max(0, lastDraw + 14 - view.performance.now()) : 26;
    function draw(time) {
      lastDraw = view.performance.now();
      callback(time);
    }
    const id = view.requestAnimationFrame(time => {
      if (pending.get(id) !== job) return;
      pending.delete(id);
      view.clearTimeout(job.timer);
      draw(time);
    });
    pending.set(id, job);
    job.timer = view.setTimeout(() => {
      if (pending.get(id) !== job || doc.hidden) return;
      cancel(view, id);
      draw(view.performance.now());
    }, delay);
    return id;
  }
  return {request, cancel};
}
