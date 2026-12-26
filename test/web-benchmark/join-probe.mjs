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
  const raf = track(), timer = track(), socket = track();
  const interval = setInterval(timer, 20);
  window.stats.probe = {
    raf, socket,
    finish() {
      const end = performance.now();
      document.removeEventListener("visibilitychange", changed);
      clearInterval(interval);
      delete window.stats.probe;
      return { startEpochMs: performance.timeOrigin + start, elapsedMs: end - start, visibility,
        maxFrameCallbackGap: raf(end), maxTimerGap: timer(end), maxMessageGap: socket(end) };
    },
  };
}

// Use the two pages' performance time origins to compare Chrome events on the
// same machine without including Playwright round trips in their timestamps.
export function joinTimeline(probe, navigationEpochMs, clickedMs, firstReadyMs) {
  const { startEpochMs, ...trace } = probe;
  const navigationMs = navigationEpochMs - startEpochMs;
  return { ...trace, navigationMs, startClickMs: navigationMs + clickedMs,
    firstReadyMs: navigationMs + firstReadyMs };
}
