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

export function ackReport(lines, echoes, firstOffset = 0, pen = []) {
  const groups = [], samples = [], storage = [];
  const inserts = [], burstInserts = [];
  const followers = [], followAcks = [], followPen = [];
  let previousCommit = 0;
  let records = 0;
  const penByOffset = new Map(pen);
  assert.equal(penByOffset.size, pen.length, "duplicate pen offset");
  let worstPen = null;
  let penOnlyWorst = null;
  let slow = 0, end = 0;
  for (const line of lines) {
    if (end === echoes.length) break;
    const [tag, from, to, queue, prepare, commit, publish, insert, rows] = line.split(" ");
    assert(tag === "ack" && +from === end && Number.isSafeInteger(+to) && +to > end &&
      +to <= echoes.length, "invalid log range");
    assert([queue, prepare, commit, publish].every(t => /^\d+$/.test(t)), "invalid timing");
    const group = {from: end, to: +to, queueMs: queue / 1000, prepareMs: prepare / 1000,
      commitMs: commit / 1000, publishMs: publish / 1000, ackMaxMs: 0, slow: 0};
    const followsSlow = previousCommit >= 8;
    if (followsSlow) followers.push(group.queueMs);
    previousCommit = group.from >= firstOffset ? group.commitMs : 0;
    for (; end < +to; end++) {
      const ms = echoes[end];
      const penMs = penByOffset.get(end);
      if (penMs != null) {
        assert(ms === 0 && Number.isFinite(penMs) && penMs >= 0, "invalid pen echo");
        if (followsSlow) followPen.push(penMs);
        if (!worstPen || penMs > worstPen.ackMs) {
          worstPen = {offset: end, ackMs: penMs, firstInGroup: end === group.from,
            queueMs: group.queueMs, commitMs: group.commitMs, publishMs: group.publishMs};
        }
        penByOffset.delete(end);
      }
      if (ms === 0) continue;
      assert(Number.isFinite(ms) && ms > 0, "invalid echo time");
      samples.push(ms);
      if (followsSlow) followAcks.push(ms);
      group.ackMaxMs = Math.max(group.ackMaxMs, ms);
      if (ms >= 100) group.slow++;
    }
    slow += group.slow;
    if (group.ackMaxMs) groups.push(group);
    // Measure storage separately even for traces without pen echo timestamps.
    if (group.from >= firstOffset) {
      storage.push(group.commitMs);
      if (insert != null) {
        assert(/^\d+$/.test(insert) && Number.isSafeInteger(+rows) &&
          +rows >= 1 && +rows <= group.to - group.from, "invalid database counters");
        records += +rows;
        inserts.push(insert / 1000);
        if (group.to - group.from >= 8) burstInserts.push(insert / 1000);
      }
      if (!group.ackMaxMs && (!penOnlyWorst || group.commitMs > penOnlyWorst.commitMs)) {
        const {from, to, queueMs, commitMs, publishMs} = group;
        penOnlyWorst = {from, to, queueMs, commitMs, publishMs};
      }
    }
  }
  assert(end === echoes.length && samples.length && storage.length, "missing measured echoes");
  assert.equal(penByOffset.size, 0, "unmatched pen echoes");
  assert(!inserts.length || inserts.length === storage.length, "incomplete database counters");
  const timings = {};
  for (const key of ["queueMs", "prepareMs", "commitMs", "publishMs"]) {
    timings[key] = stats(groups.map(g => g[key]));
  }
  return {count: samples.length, slow, ackMs: stats(samples), writerGroups: groups.length,
    ...(pen.length && {pen: {count: pen.length, ackMs: stats(pen.map(([, ms]) => ms)), worstPen}}),
    allGroups: storage.length, allCommitMs: stats(storage), penOnlyWorst,
    afterSlow: {groups: followers.length, queueMs: followers.length ? stats(followers) : null,
      writers: followAcks.length, ackMs: followAcks.length ? stats(followAcks) : null,
      pen: followPen.length, penMs: followPen.length ? stats(followPen) : null},
    ...(inserts.length && {db: {records, batches: end - firstOffset, insertMs: stats(inserts),
      burstInsertMs: burstInserts.length ? stats(burstInserts) : null}}),
    ...timings, worst: groups.sort((a, b) => b.ackMaxMs - a.ackMaxMs).slice(0, 3)};
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  assert(process.argv.length > 2, "Supply one or more ACK profile directories");
  for (const dir of process.argv.slice(2)) {
    const read = name => readFileSync(resolve(dir, name), "utf8");
    const run = JSON.parse(read("report.json")).runs[0];
    const pen = run.browserPen?.ackMs ? JSON.parse(read("pen-echoes.json")) : [];
    if (run.browserPen?.ackMs) assert.equal(pen.length, run.browserPen.batches);
    const report = ackReport(read("commits.txt").trim().split(/\r?\n/),
      JSON.parse(read("echoes.json")), run.writers + 1, pen);
    // Early traces included up to three cache checks in the run summary.
    // The echo array ends at the end of the timed workload.
    assert.equal(report.count, run.batches - run.writers - 1 - (run.browserPen?.batches ?? 0));
    if (report.count === run.totalAcks) assert.equal(report.slow, run.slowAcks);
    console.log(JSON.stringify({dir,
      senderLoopMaxMs: stats(run.windows.map(w => w.senderLoopMaxMs)), ...report}, null, 2));
  }
}
