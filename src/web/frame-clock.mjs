// SPDX-License-Identifier: GPL-3.0-or-later
// Inlined into the WASM bindings by build.mjs. Keep the browser's global
// rAF (including other scripts, startup and benchmark probes) untouched.
export function createFrameClock() {
  const pending = new Map();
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
    const id = view.requestAnimationFrame(time => {
      if (pending.get(id) !== job) return;
      pending.delete(id);
      view.clearTimeout(job.timer);
      callback(time);
    });
    pending.set(id, job);
    job.timer = view.setTimeout(() => {
      if (pending.get(id) !== job || doc.hidden) return;
      cancel(view, id);
      callback(view.performance.now());
    }, 26);
    return id;
  }
  return {request, cancel};
}
