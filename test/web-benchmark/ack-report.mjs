// SPDX-License-Identifier: GPL-3.0-or-later
// Offsets join server commit groups to measured writer echoes. Browser pen
// batches share the log but have no matching synthetic writer latency.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { pathToFileURL } from "node:url";

function stats(values) {
  const sorted = values.toSorted((a, b) => a - b);
  const q = p => +sorted[Math.ceil(p * sorted.length) - 1].toFixed(3);
  return {p50: q(.5), p95: q(.95), p99: q(.99), max: q(1)};
}

export function ackReport(lines, echoes) {
  const groups = [], samples = [];
  let slow = 0, end = 0;
  for (const line of lines) {
    if (end === echoes.length) break;
    const [tag, from, to, queue, prepare, commit, publish] = line.split(" ");
    assert(tag === "ack" && +from === end && Number.isSafeInteger(+to) && +to > end &&
      +to <= echoes.length, "invalid log range");
    assert([queue, prepare, commit, publish].every(t => /^\d+$/.test(t)), "invalid timing");
    const group = {from: end, to: +to, queueMs: queue / 1000, prepareMs: prepare / 1000,
      commitMs: commit / 1000, publishMs: publish / 1000, ackMaxMs: 0, slow: 0};
    for (; end < +to; end++) {
      const ms = echoes[end];
      if (ms === 0) continue;
      assert(Number.isFinite(ms) && ms > 0, "invalid echo time");
      samples.push(ms);
      group.ackMaxMs = Math.max(group.ackMaxMs, ms);
      if (ms >= 100) group.slow++;
    }
    slow += group.slow;
    if (group.ackMaxMs) groups.push(group);
  }
  assert(end === echoes.length && samples.length, "missing measured echoes");
  const timings = {};
  for (const key of ["queueMs", "prepareMs", "commitMs", "publishMs"]) {
    timings[key] = stats(groups.map(g => g[key]));
  }
  return {count: samples.length, slow, ackMs: stats(samples), writerGroups: groups.length,
    ...timings, worst: groups.sort((a, b) => b.ackMaxMs - a.ackMaxMs).slice(0, 3)};
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  assert(process.argv.length > 2, "Supply one or more ACK profile directories");
  for (const dir of process.argv.slice(2)) {
    const read = name => readFileSync(resolve(dir, name), "utf8");
    const report = ackReport(read("commits.txt").trim().split(/\r?\n/), JSON.parse(read("echoes.json")));
    const run = JSON.parse(read("report.json")).runs[0];
    // Early traces included up to three cache checks in the run summary.
    // The echo array ends at the end of the timed workload.
    assert.equal(report.count, run.batches - run.writers - 1 - (run.browserPen?.batches ?? 0));
    if (report.count === run.totalAcks) assert.equal(report.slow, run.slowAcks);
    console.log(JSON.stringify({dir,
      senderLoopMaxMs: stats(run.windows.map(w => w.senderLoopMaxMs)), ...report}, null, 2));
  }
}
