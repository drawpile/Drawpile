// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import test from "node:test";
import { runInNewContext } from "node:vm";
import { startJoinProbe, joinTimeline } from "./join-probe.mjs";

test("measure callbacks through the end of a stalled join and remove listeners", () => {
  let now = 200, timer;
  const document = Object.assign(new EventTarget(), { visibilityState: "visible" });
  const stats = {};
  class WebGL2RenderingContext { blitFramebuffer(n) { return n; } }
  const gl = new WebGL2RenderingContext();
  const original = gl.blitFramebuffer;
  runInNewContext(`(${startJoinProbe})()`, {
    window: { stats, WebGL2RenderingContext }, document, performance: { now: () => now, timeOrigin: 1000 },
    setInterval(callback, ms) { assert.equal(ms, 20); timer = callback; return 1; },
    clearInterval(id) { assert.equal(id, 1); timer = undefined; },
  });
  now += 16;
  stats.probe.raf();
  for (let i = 1; i <= 10; i++) {
    now = 200 + 20 * i;
    timer();
    if (i % 2 === 1) assert.equal(gl.blitFramebuffer(i), i);
    if (i === 2) {
      document.visibilityState = "hidden";
      document.dispatchEvent(new Event("visibilitychange"));
    }
  }
  const trace = joinTimeline(stats.probe.finish(), 1210, 25, 175);
  document.dispatchEvent(new Event("visibilitychange"));
  assert.equal(trace.visibility.length, 2);
  assert.equal(trace.visibility[1].ms, 40);
  assert.equal(trace.startClickMs, 35);
  assert.equal(trace.beforeClickMaxMs, 19);
  assert.equal(trace.afterClickMaxMs, 165);
  assert.equal(trace.firstReadyMs, 185);
  assert.equal(trace.maxTimerGap.ms, 20);
  assert.equal(trace.maxFrameCallbackGap.ms, 184);
  assert.equal(trace.copies, 5);
  assert.equal(trace.maxBlitGap.ms, 40);
  assert.equal(gl.blitFramebuffer, original);
  assert.equal(trace.maxFrameCallbackGap.fromMs, 16);
  assert.equal(trace.maxMessageGap.ms, 200);
  assert.equal(stats.probe, undefined);
  assert.equal(timer, undefined);
});
