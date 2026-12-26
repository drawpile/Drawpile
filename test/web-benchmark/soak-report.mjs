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
  }
}
