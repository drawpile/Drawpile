// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import test from "node:test";
import { gpuCpuRate, steadyWindows } from "./gpu-cpu.mjs";

const sample = (elapsedMs, cpuTime, id = 7) =>
  ({elapsedMs, chrome: {processes: [{type: "GPU", id, cpuTime}]}});

test("GPU CPU rate uses observed seconds and requires a continuous process", () => {
  const a = sample(5000, 1), b = sample(13000, 2);
  assert.equal(gpuCpuRate([a, b]), 0.125);
  assert.equal(gpuCpuRate([a, sample(8000, 1.5, 8), b]), null);
  assert.equal(gpuCpuRate([a, {elapsedMs: 8000}, b]), null);
  assert.equal(gpuCpuRate([a, sample(8000, 0), b]), null);
  assert.equal(gpuCpuRate([a, a]), null);
  assert.equal(gpuCpuRate([b]), null);
});

test("steady phases exclude both a long join and the partial window", () => {
  const w = [6, 12, 18, 24, 30, 36].map(t => sample(t * 1000, t));
  assert.deepEqual(steadyWindows(w, {beganMs: 12100, readyMs: 20100}),
    {before: w.slice(0, 2), after: w.slice(4)});
  assert.deepEqual(steadyWindows(w), {before: w, after: []});
});
