// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import test from "node:test";
import { createFrameClock } from "../../src/web/frame-clock.mjs";

function fixture() {
  const frames = new Map(), timers = new Map(), times = [];
  const clock = createFrameClock();
  let next = 0;
  const view = {
    document: {hidden: false, body: {hasAttribute: name => name === "data-ready"}},
    performance: {now: () => 27},
    requestAnimationFrame(fn) { frames.set(++next, fn); return next; },
    cancelAnimationFrame(id) { frames.delete(id); },
    setTimeout(fn, ms) { fn.delay = ms; timers.set(++next, fn); return next; },
    clearTimeout(id) { timers.delete(id); },
  };
  const request = () => clock.request(view, time => times.push(time));
  return {view, frames, timers, times, clock, request};
}

test("a delayed app frame is submitted once, even when the old callback fires", () => {
  const {frames, timers, times, request} = fixture();
  const id = request(), stale = frames.get(id);
  assert.equal([...timers.values()][0].delay, 26);
  [...timers.values()][0]();
  assert.equal(frames.size, 0);
  assert.equal(timers.size, 0);
  const next = request();
  stale(40);
  frames.get(next)(50);
  assert.deepEqual(times, [27, 50]);
  assert.equal(timers.size, 0);
});

test("fast ink can draw early without holding up a native frame or double drawing", () => {
  const {view, frames, timers, times, clock, request} = fixture();
  view.document.body.hasAttribute = () => true;
  let now = 10;
  view.performance.now = () => now;
  request();
  const first = [...timers.values()][0];
  assert.equal(first.delay, 0);
  first();
  now = 16;
  const id = request();
  const deferred = [...timers.values()][0];
  assert.equal(deferred.delay, 8);
  now = 18;
  frames.get(id)(18);
  deferred();
  now = 42;
  const cancelled = request();
  const draw = [...timers.values()][0];
  assert.equal(draw.delay, 0);
  clock.cancel(view, cancelled);
  draw();
  assert.deepEqual(times, [10, 18]);
  view.document.body.hasAttribute = name => name === "data-ready";
  request();
  assert.equal([...timers.values()][0].delay, 26);
});

test("normal frames and explicit cancellation disarm their own timers", () => {
  const {view, frames, timers, times, clock, request} = fixture();
  const active = request(), cancelled = request(), late = [...timers.values()];
  clock.cancel(view, cancelled);
  frames.get(active)(16);
  for (const fn of late) fn();
  assert.equal(timers.size, 0);
  assert.deepEqual(times, [16]);
});

test("hidden tabs and loading screens stay on the native browser clock", () => {
  const {view, frames, timers, times, request} = fixture();
  const id = request();
  view.document.hidden = true;
  [...timers.values()][0]();
  assert.deepEqual(times, []);
  frames.get(id)(101);
  request();
  view.document.hidden = false;
  view.document.body = null;
  request();
  assert.equal(timers.size, 0);
  assert.deepEqual(times, [101]);
});
