// SPDX-License-Identifier: GPL-3.0-or-later
// Count actual rAF timestamp differences before summary() rounds them.
// Thresholds are inclusive and nested. A long interval is one observation,
// not a claim about how many frames the compositor displayed or dropped.
export function frameCounts(gaps) {
  let over25 = 0, over50 = 0, over100 = 0;
  for (const ms of gaps) {
    if (ms >= 25) over25++;
    if (ms >= 50) over50++;
    if (ms >= 100) over100++;
  }
  return { total: gaps.length, over25, over50, over100 };
}

// Older logs keep just the rounded maximum of each window. Retain the
// distinction between affected windows and individually observed pauses.
export function pauseSummary(windows, complete) {
  const known = windows.filter(row => row.frameGapMs != null);
  const affected = known.filter(row => row.frameCounts
    ? row.frameCounts.over25 > 0 : row.frameGapMs.max >= 25);
  const worst = known.reduce((current, row) =>
    !current || row.frameGapMs.max > current.frameGapMs.max ? row : current, null);
  const exact = complete?.browser?.frameCounts;
  const partial = known.length && known.every(row => row.frameCounts)
    ? known.reduce((sum, row) => {
      for (const key of Object.keys(sum)) sum[key] += row.frameCounts[key];
      return sum;
    }, frameCounts([])) : null;
  return {
    sampled: known.length, affected: affected.length, missing: windows.length - known.length,
    worst, counts: exact ?? partial, fullRun: !!exact,
  };
}
