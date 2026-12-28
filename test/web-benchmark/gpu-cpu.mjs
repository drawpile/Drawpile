// SPDX-License-Identifier: GPL-3.0-or-later
// The first sample anchors the counter. Use actual elapsed time since
// six-second windows can drift, especially during a new tab's startup.
export function gpuCpuRate(windows) {
  if (windows.length < 2) return null;
  let first, previous;
  for (const w of windows) {
    const gpu = w.chrome?.processes.find(p => p.type === "GPU");
    if (gpu?.id == null || !Number.isFinite(gpu.cpuTime)) return null;
    if (previous && (gpu.id !== previous.id || gpu.cpuTime < previous.cpuTime)) return null;
    first ??= gpu;
    previous = gpu;
  }
  const elapsed = windows.at(-1).elapsedMs - windows[0].elapsedMs;
  return elapsed > 0 ? 1000 * (previous.cpuTime - first.cpuTime) / elapsed : null;
}

// Keep windows straddling page creation and sync out of both steady phases.
export function steadyWindows(windows, midJoin) {
  if (!midJoin) return {before: windows, after: []};
  return {
    before: windows.filter(t => t.elapsedMs < midJoin.beganMs),
    after: windows.filter((_, i) => i && windows[i - 1].elapsedMs >= midJoin.readyMs),
  };
}
