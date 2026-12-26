// SPDX-License-Identifier: GPL-3.0-or-later
// Read completed 6 s windows without opening the live room database.
import assert from "node:assert/strict";
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";

const dirs = process.argv.slice(2);
assert(dirs.length, "Usage: node soak-report.mjs results/load-… [results/load-…]");
const mb = bytes => (bytes / 1e6).toFixed(1);
for (const dir of dirs) {
  // The last line may still be in the process of being appended.
  const lines = readFileSync(join(dir, "windows.jsonl"), "utf8").split("\n").slice(0, -1);
  const report = join(dir, "report.json");
  const done = existsSync(report) ? JSON.parse(readFileSync(report, "utf8")).runs : [];
  console.log("### " + dir + "\n");
  const groups = new Map();
  for (const line of lines) {
    const r = JSON.parse(line);
    if (!groups.has(r.writers)) groups.set(r.writers, []);
    groups.get(r.writers).push(r);
  }
  for (const group of groups.values()) {
    const {writers, pattern, interval = 100} = group[0];
    assert(group.every((r,i) => r.pattern === pattern && (r.interval ?? 100) === interval
      && (!i || r.elapsedMs > group[i-1].elapsedMs)),
      "Expected a single drawing run per writer count");
    const complete = done.find(run => run.writers === writers && run.pattern === pattern);
    console.log(`${writers}人 / ${pattern} / 6点ごとに${interval} ms / ${complete ? "完了" : "最終結果なし"}\n`);
    console.log("| 経過秒 | WASM MB | 区間増分 MB | サーバー常駐 / ピーク MB | 最大フレーム間隔 ms | 長いタスク | 最大未反映バッチ数 |");
    console.log("|---:|---:|---:|---:|---:|---:|---:|");
    for (let i = 0; i < group.length; i += 10) {
      const part = group.slice(i, i + 10);
      const end = part.at(-1);
      const delta = i ? mb(end.wasmBytes - group[i-1].wasmBytes) : "—";
      const gap = part.every(r => r.frameGapMs) ? Math.max(...part.map(r => r.frameGapMs.max)) : "欠測";
      const tasks = part.reduce((sum, r) => sum + r.tasks, 0);
      const lag = Math.max(0, ...part.map(r => r.target - r.offset));
      const mem = end.serverMemory;
      const server = mem ? mb(mem.rssBytes) + " / " + mb(mem.peakBytes) : "—";
      console.log(`| ${Math.round(end.elapsedMs/1000)} | ${mb(end.wasmBytes)} | ${delta} | ${server} | ${gap} | ${tasks} | ${lag} |`);
    }
    console.log();
    if (complete?.totalAcks) {
      console.log(`100 ms以上の ACK は全${complete.totalAcks}件中${complete.slowAcks}件、最大${complete.ackMs.max} ms。\n`);
    }
    for (const row of group.filter(r => r.slowAcks)) {
      console.log(`- 約${Math.round(row.elapsedMs / 1000)}秒までの計測区間で ACK 100 ms以上が${row.slowAcks}件、最大${row.ackMs.max} ms`);
    }
    if (group.some(r => r.slowAcks)) console.log();
    if (complete?.midJoin) {
      const { beganMs, joinMs, firstReady, wasmBytes, incumbent, finalOffset, png } = complete.midJoin;
      assert.equal(complete.batches, finalOffset);
      assert.equal(complete.replay.png, png);
      const mode = complete.midJoin.joinProcess === "separate" ? "別の Chrome" : "同じ Chrome";
      console.log(`描画開始${(beganMs / 1000).toFixed(1)}秒後に${mode}から参加。表示まで${(joinMs / 1000).toFixed(2)}秒、`
        + `初回同期までの受信量${mb(firstReady.bytes)} MB、表示時の WASM ${mb(wasmBytes)} MB。\n`);
      console.log(`参加中の既存画面は最大フレーム間隔${incumbent.frameGapMs?.max ?? "欠測"} ms、`
        + `長いタスク${incumbent.longTasks}件、ACK p95 ${incumbent.ackMs.p95} ms。終了時の PNG 一致。\n`);
    }
  }
}
