// SPDX-License-Identifier: GPL-3.0-or-later
// Passed to page.evaluate. Keep the function self-contained. The first and
// last intervals are clipped to the observation window, even if no callbacks
// run at all (e.g. when a tab becomes hidden).
export function startJoinProbe() {
  const start = performance.now();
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
  let copies = 0;
  if (original) gl.blitFramebuffer = function(...args) {
    const result = original.apply(this, args);
    copies++;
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
