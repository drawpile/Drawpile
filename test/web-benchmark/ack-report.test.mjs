// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import test from "node:test";
import { ackReport } from "./ack-report.mjs";

test("correlate echoes with commit ranges and ignore setup and browser-only groups", () => {
  const data = ackReport(["ack 0 1 0 0 800000 0", "ack 1 4 2000 100 100000 80",
    "ack 4 5 0 0 900000 0", "ack 5 6 100 100 900 100"], [0, 101, 0, 100, 0, 3]);
  assert.equal(data.count, 3);
  assert.equal(data.slow, 2);
  assert.equal(data.writerGroups, 2);
  assert.equal(data.commitMs.max, 100);
  assert.equal(data.worst[0].from, 1);
  assert.equal(data.worst[0].queueMs, 2);
  assert.equal(data.worst[0].publishMs, .08);
});

test("incomplete timing logs cannot be mistaken for a fast run", () => {
  assert.throws(() => ackReport(["ack 1 2 0 0 0 0"], [1, 2]));
  assert.throws(() => ackReport(["ack 0 1 0 0 0 0"], [1, 2]));
  assert.throws(() => ackReport(["ack 0 2 0 0"], [1, 2]));
});
