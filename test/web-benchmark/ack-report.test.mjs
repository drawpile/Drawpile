// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import test from "node:test";
import { ackReport } from "./ack-report.mjs";

test("correlate echoes with commit ranges and ignore setup and browser-only groups", () => {
  const data = ackReport(["ack 0 1 0 0 950000 0", "ack 1 4 2000 100 100000 80",
    "ack 4 5 0 0 900000 0", "ack 5 6 100 100 900 100"], [0, 101, 0, 100, 0, 3], 1);
  assert.equal(data.count, 3);
  assert.equal(data.slow, 2);
  assert.equal(data.writerGroups, 2);
  assert.equal(data.commitMs.max, 100);
  assert.equal(data.allCommitMs.max, 900);
  assert.equal(data.allGroups, 3);
  assert.equal(data.penOnlyWorst.from, 4);
  assert.equal(data.worst[0].from, 1);
  assert.equal(data.worst[0].queueMs, 2);
  assert.equal(data.worst[0].publishMs, .08);
});

test("incomplete timing logs cannot be mistaken for a fast run", () => {
  assert.throws(() => ackReport(["ack 1 2 0 0 0 0"], [1, 2]));
  assert.throws(() => ackReport(["ack 0 1 0 0 0 0"], [1, 2]));
  assert.throws(() => ackReport(["ack 0 2 0 0"], [1, 2]));
});

test("measure only direct followers of slow measured commits, including pen-only commits", () => {
  const groups = ["ack 0 1 0 0 50000 0", "ack 1 2 9000 0 8000 0", "ack 2 4 4000 0 7999 0",
    "ack 4 5 18000 0 60000 0"];
  const data = ackReport(groups, [0, 0, 12, 0, 100], 1, [[1, 18], [3, 14]]);
  assert.equal(data.afterSlow.groups, 1);
  assert.equal(data.afterSlow.queueMs.max, 4);
  assert.equal(data.afterSlow.ackMs.max, 12);
  assert.equal(data.afterSlow.penMs.max, 14);
  assert.equal(data.afterSlow.writers, 1);
  assert.equal(data.afterSlow.pen, 1);
});

test("count redb rows per commit excluding setup and including pen-only groups", () => {
  const lines = ["ack 0 1 1 2 3 4 999 1", "ack 1 9 1 2 3 4 50 1", "ack 9 10 1 2 3 4 77 1"];
  const echoes = [0, ...Array(8).fill(3), 0];
  const {db} = ackReport(lines, echoes, 1);
  assert.equal(db.records, 2);
  assert.equal(db.batches, 9);
  assert.equal(db.insertMs.max, .077);
  assert.equal(db.burstInsertMs.max, .05);
  for (const suffix of ["", " 10", " 10 0", " 10 2"]) {
    assert.throws(() => ackReport([...lines.slice(0, 2), "ack 9 10 1 2 3 4" + suffix], echoes, 1));
  }
});

test("browser echoes stay separate even when writers share their commit", () => {
  const lines = ["ack 0 2 500 300 1000 120", "ack 2 3 30 40 900 10"];
  const report = ackReport(lines, [4, 0, 0], 0, [[1, 13], [2, 3]]);
  assert.equal(report.pen.ackMs.max, 13);
  assert.equal(report.pen.worstPen.firstInGroup, false);
  assert.equal(report.pen.worstPen.commitMs, 1);
  assert.equal(report.ackMs.max, 4);
  assert.throws(() => ackReport(lines, [4, 0, 0], 0, [[0, 1]]));
});
