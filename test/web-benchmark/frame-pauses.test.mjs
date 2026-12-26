// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import test from "node:test";
import { frameCounts, pauseSummary } from "./frame-pauses.mjs";

test("frame pauses use inclusive thresholds before rounding", () => {
  assert.deepEqual(frameCounts([16.67, 24.999, 25, 49.999, 50, 99.999, 100]),
    { total: 7, over25: 5, over50: 3, over100: 1 });
});

test("windows and individual pauses remain distinct and missing data is explicit", () => {
  const windows = [
    { frameGapMs: { max: 25 }, frameCounts: frameCounts([24.999]) },
    { frameGapMs: { max: 200 }, frameCounts: frameCounts([100, 200]) },
    { frameGapMs: null, frameCounts: frameCounts([]) },
  ];
  const summary = pauseSummary(windows);
  assert.deepEqual(summary, {
    sampled: 2, affected: 1, missing: 1, worst: windows[1],
    counts: { total: 3, over25: 2, over50: 2, over100: 2 }, fullRun: false,
  });
  const counts = frameCounts([24.999, 100, 200, 41]);
  const done = pauseSummary(windows, { browser: { frameCounts: counts } });
  assert.equal(done.fullRun, true);
  assert.deepEqual(done.counts, counts);
  assert.deepEqual(windows[0].frameCounts, frameCounts([24.999]));
});

test("legacy maxima do not become individual pause counts", () => {
  const legacy = [{ frameGapMs: { max: 33.3 } }, { frameGapMs: { max: 16.7 } }];
  const summary = pauseSummary(legacy, { browser: {} });
  assert.equal(summary.counts, null);
  assert.equal(summary.affected, 1);
  assert.equal(pauseSummary([{frameGapMs: null}]).worst, null);
});
