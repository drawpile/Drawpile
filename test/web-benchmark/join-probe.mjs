// SPDX-License-Identifier: GPL-3.0-or-later
// Passed to page.evaluate. Keep the function self-contained. The first and
// last intervals are clipped to the observation window, even if no callbacks
// run at all (e.g. when a tab becomes hidden).
export function startJoinProbe() {
  const start = performance.now();
  const tracing = window.stats.present;
  let raw = false;
  const samples = [], pens = [];
  const pen = e => {
    if (e.pointerType !== "pen" || !e.buttons) return;
    if (e.type === "pointerdown") raw = false;
    if (e.type === "pointerrawupdate") raw = true;
    if (raw && e.type === "pointermove") return;
    pens.push(performance.now()-start);
  };
  const inputs = ["pointerdown","pointermove","pointerrawupdate"];
  if (tracing) {
    performance.mark("dp-present-start");
    for (const name of inputs) window.addEventListener(name, pen, true);
  }
  const visibility = [{ ms: 0, state: document.visibilityState }];
  const changed = () => visibility.push({ ms: performance.now() - start, state: document.visibilityState });
  document.addEventListener("visibilitychange", changed);
  function track() {
    let last = start;
    let max = { ms: 0, fromMs: 0, toMs: 0 };
    return (now = performance.now()) => {
      if (now - last > max.ms) max = { ms: now - last, fromMs: last - start, toMs: now - start };
      last = now;
      return max;
    };
  }
  const frameTimes = [];
  const raf = track(), timer = track(), socket = track();
  // Observe the final canvas copy independently of rAF. A submitted copy
  // does not guarantee that Chrome's compositor displayed that frame.
  const blit = track();
  const gl = window.WebGL2RenderingContext?.prototype;
  const original = gl?.blitFramebuffer;
  // Snapshot state once. Synchronous GL queries on every copy can turn
  // a GPU stall into a main-thread stall. Track changes until finish().
  let box, active;
  const saved = {};
  if (tracing && original) for (const name of ["scissor", "enable", "disable"]) {
    saved[name] = gl[name];
    gl[name] = function(...args) {
      if (name === "scissor") box = args;
      else if (args[0] === this.SCISSOR_TEST) active = name === "enable";
      return saved[name].apply(this,args);
    };
  }
  let copies = 0;
  if (original) gl.blitFramebuffer = function(...args) {
    const result = original.apply(this, args);
    copies++;
    if (tracing && copies < 4096) {
      // Tag the actual WebGL buffer, never a separate DOM layer. Two
      // 24px squares encode a 12-bit serial on the benchmark toolbar.
      const ctx = this;
      box ??= ctx.getParameter(ctx.SCISSOR_BOX);
      active ??= ctx.isEnabled(ctx.SCISSOR_TEST);
      saved.enable.call(ctx,ctx.SCISSOR_TEST);
      for (let i=0; i<2; i++) {
        const n = copies >> (6*i);
        saved.scissor.call(ctx,24*i, ctx.drawingBufferHeight-24, 24, 24);
        ctx.clearBufferfv(ctx.COLOR, 0, [(n&3)/3, (n>>2&3)/3, (n>>4&3)/3, 1]);
      }
      saved.scissor.apply(ctx,box);
      if (!active) saved.disable.call(ctx,ctx.SCISSOR_TEST);
      samples.push({copy:performance.now()-start, pens:pens.splice(0)});
    }
    blit();
    return result;
  };
  const interval = setInterval(timer, 20);
  window.stats.probe = {
    raf() {
      const now = performance.now();
      frameTimes.push(now - start);
      raf(now);
    }, socket,
    finish() {
      const end = performance.now();
      if (tracing) {
        if (original) Object.assign(gl, saved);
        performance.mark("dp-present-end");
        for (const name of inputs) window.removeEventListener(name, pen, true);
        delete window.stats.present;
        window.stats.presentationSamples = {start:performance.timeOrigin+start, samples, trailing:pens.length};
      }
      document.removeEventListener("visibilitychange", changed);
      clearInterval(interval);
      if (original) gl.blitFramebuffer = original;
      delete window.stats.probe;
      return { startEpochMs: performance.timeOrigin + start, elapsedMs: end - start, visibility, frameTimes,
        copies, maxBlitGap: copies ? blit(end) : null,
        maxFrameCallbackGap: raf(end), maxTimerGap: timer(end), maxMessageGap: socket(end) };
    },
  };
}

// Use the two pages' performance time origins to compare Chrome events on the
// same machine without including Playwright round trips in their timestamps.
export function joinTimeline(probe, navigationEpochMs, clickedMs, firstReadyMs) {
  const { startEpochMs, frameTimes, ...trace } = probe;
  const navigationMs = navigationEpochMs - startEpochMs;
  const startClickMs = navigationMs + clickedMs;
  // Split a callback gap straddling the click at the actual event time.
  const maxGap = (begin, end) => {
    let last = begin, max = 0;
    for (const t of frameTimes) {
      if (t <= begin || t >= end) continue;
      max = Math.max(max, t - last);
      last = t;
    }
    return Math.max(max, end - last);
  };
  return { ...trace, navigationMs, startClickMs,
    beforeClickMaxMs: maxGap(0, startClickMs),
    afterClickMaxMs: maxGap(startClickMs, trace.elapsedMs),
    firstReadyMs: navigationMs + firstReadyMs };
}
