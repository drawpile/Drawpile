// SPDX-License-Identifier: GPL-3.0-or-later
// Usage: node gl-report.mjs results/load-XXXXXX [results/load-YYYYYY ...]
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";

function distribution(values) {
  if (!values.length) return null;
  const sorted = values.toSorted((a, b) => a - b);
  const q = p => +sorted[Math.ceil(p * sorted.length) - 1].toFixed(3);
  return {count: sorted.length, median: q(.5), p95: q(.95), p99: q(.99), max: q(1)};
}

function timing(profiles) {
  const samples = profiles.flatMap(gl => gl.drawToBlitMs ?? []);
  const queries = profiles.flatMap(gl => gl.timings ?? []);
  const phase = name => distribution(queries.filter(q => q.phase === name).map(q => q.ms));
  return {
    drawToBlitMs: distribution(samples),
    over8ms: samples.length ? samples.filter(ms => ms > 8).length : null,
    drawOnlyMs: phase("draw"), blitOnlyMs: phase("blit"),
    submitMs: distribution(queries.map(q => q.submitMs)),
  };
}

function profile(windows) {
  if (!windows.length) return null;
  const observers = windows.flatMap(w => w.observer?.gl ?? []);
  const gpu = w => w.chrome?.processes.find(p => p.type === "GPU");
  const parent = w => w.chrome?.processes.find(p => p.type === "browser");
  const a = windows[0], b = windows.at(-1);
  const first = gpu(a), last = gpu(b);
  // CPU accounting excludes the first window in this group. Never
  // subtract cumulative CPU time across two different processes.
  const span = (b.elapsedMs - a.elapsedMs) / 1000;
  return {
    ...timing(windows.map(w => w.gl)),
    observer: observers.length ? timing(observers) : null,
    browserGrowthBytes: parent(a)?.id === parent(b)?.id && parent(a)?.privateBytes && parent(b)?.privateBytes
      ? parent(b).privateBytes - parent(a).privateBytes : null,
    incumbentWritesBytes: a.historyWrites && b.historyWrites ? b.historyWrites.stored - a.historyWrites.stored : null,
    observerWritesBytes: a.observer && b.observer ? b.observer.historyWrites.stored - a.observer.historyWrites.stored : null,
    gpuProcessCpuSecondsPerSecond: span > 0 && first && last && first.id === last.id
      ? +((last.cpuTime - first.cpuTime) / span).toFixed(3) : null,
    gpuPrivateBytes: distribution(windows.flatMap(w => gpu(w)?.privateBytes ?? [])),
    chromePrivateBytes: distribution(windows.flatMap(w => w.chrome?.privateBytes ?? [])),
    maxFrameGapMs: distribution(windows.flatMap(w => w.frameGapMs?.max ?? []))?.max ?? null,
  };
}

assert(process.argv.length > 2, "Supply one or more load result directories");
for (const directory of process.argv.slice(2)) {
  const report = JSON.parse(readFileSync(resolve(directory, "report.json"), "utf8"));
  for (const run of report.runs) {
    const {windows, midJoin} = run;
    const {gl} = windows.at(-1);
    assert(gl?.calls.blitFramebuffer, "Run WebGL2 with DRAWPILE_PROFILE_GL=1");
    const before = midJoin ? windows.filter(t => t.elapsedMs < midJoin.beganMs) : windows;
    // The sample crossing the join includes both one- and two-page work.
    // Skip it for the steady-state comparison but include it in totals.
    const after = midJoin ? windows.filter((_, i) => i && windows[i-1].elapsedMs >= midJoin.readyMs) : [];
    console.log(JSON.stringify({
      directory, browser: report.browser, writers: run.writers, elapsedMs: run.elapsedMs,
      textureBytes: gl.live, peakTextureBytes: gl.peak, uploadedBytes: gl.uploaded,
      uploads: gl.calls.texSubImage2D, draws: gl.draws, presentations: gl.calls.blitFramebuffer,
      drawToBlitMs: distribution(windows.flatMap(w => w.gl.drawToBlitMs ?? [])),
      desynchronized: gl.context?.desynchronized, cache: midJoin?.cache,
      before: profile(before), after: profile(after), joinMs: midJoin?.joinMs,
      panTextureBytes: distribution(run.browser.pan?.map(t => t.textureBytes) ?? []),
      panWasmBytes: distribution(run.browser.pan?.map(t => t.wasmBytes) ?? []),
      png: run.replay.png,
    }, null, 2));
  }
}
