// SPDX-License-Identifier: GPL-3.0-or-later
// Render an offline chart from two completed runs. No room names, keys or
// stroke data are copied into the output.
import assert from "node:assert/strict";
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";

const [before, after, output] = process.argv.slice(2);
const resident = process.argv.includes("--resident");
const historyKey = resident ? "historyAllocatedBytes" : "historyBufferBytes";
const historyTitle = resident ? "既存画面がメモリに保持する履歴バッファの容量" : "既存画面の WASM 外の圧縮履歴";
assert(output?.endsWith(".svg"), "node plot-memory.mjs results/load-old results/load-new output.svg");
const read = (dir, name) => JSON.parse(readFileSync(join(dir, name + ".json"), "utf8"));
const jobs = [before, after].map(dir => read(dir, "run"));
for (const key of ["sizes", "pattern", "cycles", "interval", "stressUndo", "activePen",
    "joinSeconds", "joinProcess", "graphics", "joinGraphics"]) {
  assert.deepEqual(jobs[0][key], jobs[1][key], "Different conditions: " + key);
}
const { sizes, cycles, interval, joinSeconds } = jobs[0];
assert.equal(sizes.length, 1);
assert(Number.isInteger(sizes[0]) && sizes[0] > 0);
const duration = cycles * 60 * interval / 1000;
const runs = [before, after].map(dir => {
  const {windows} = read(dir, "report").runs[0];
  assert(windows.length && windows.length === duration / 6 && windows.every(w =>
    w.chrome?.privateBytes > 0 && Number.isFinite(w[historyKey])),
    "Expected complete Windows Private Bytes and history samples");
  const renderer = windows[0].chrome.processes.filter(p => p.type === "renderer")
    .sort((a, b) => b.cpuTime - a.cpuTime)[0]?.id;
  assert(renderer && windows.every(w => w.chrome.processes.some(p => p.id === renderer)),
    "Could not track the initial renderer throughout the run");
  return windows.map(w => [
    w.elapsedMs / 1000, w.chrome.privateBytes / 1e6,
    w.chrome.processes.find(p => p.id === renderer).privateBytes / 1e6,
    w[historyKey] / 1e6,
  ]);
});
const plot = [`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1040 762" role="img">
<title>${sizes[0]}人の描画中のメモリ推移</title>
<desc>変更前と変更後の Chrome 全体、既存画面の推定プロセス、${historyTitle}を6秒ごとに比較。</desc>
<style>text{font:15px "Segoe UI","Yu Gothic",sans-serif;fill:#394760}.title{font-size:23px;font-weight:bold}.head{font-weight:bold;font-size:17px}.value{font-size:19px;font-weight:bold;fill:currentColor}</style>
<rect width="1040" height="762" fill="#fafbfd"/>
<text x="32" y="42" class="title">${sizes[0]}人で${duration/60}分間描画したときのメモリ使用量</text>
<text x="32" y="73">6秒ごとの観測値（MB）</text>`];
const colors = ["#935511", "#007770"];
const x = s => 88 + s / duration * 750;
for (const [idx, heading] of ["Chrome 全体の Private Bytes", "既存画面の推定プロセスの Private Bytes", historyTitle].entries()) {
  const col = idx + 1;
  const top = 133 + idx * 204;
  const peak = Math.max(1, ...runs.flatMap(run => run.map(r => r[col])));
  const unit = 10 ** Math.floor(Math.log10(peak / 4));
  const step = Math.ceil(peak / 4 / unit) * unit;
  const y = value => top + 132 - 132 * value / (4 * step);
  plot.push(`<text class="head" x="32" y="${top - 18}">${heading}</text>`);
  for (let i = 0; i <= 4; ++i) {
    const value = i * step, pos = y(value);
    plot.push(`<path stroke="#d9e0e9" d="M88 ${pos}h750"/><text x="77" y="${pos + 5}" text-anchor="end">${value}</text>`);
  }
  for (let i = 0; i <= 6; i++) {
    plot.push(`<text x="${x(duration*i/6)}" y="${top+154}" text-anchor="middle">${+(duration*i/360).toFixed(1)}分</text>`);
  }
  if (joinSeconds) plot.push(`<path stroke="#596984" stroke-dasharray="4 4" d="M${x(joinSeconds)} ${top}v132"/><text x="${x(joinSeconds)}" y="${top-11}" text-anchor="middle">途中参加</text>`);
  runs.forEach((run, k) => {
    const d = run.map(([s, ...values]) => x(s).toFixed(1) + " " + y(values[idx]).toFixed(1)).join("L");
    const pos = top + 35 + 61*k;
    plot.push(`<path d="M${d}" stroke="${colors[k]}" stroke-width="2.3" fill="none" stroke-linejoin="round"/>
<path d="M878 ${pos-6}h20" stroke="${colors[k]}" stroke-width="3"/>
<text x="907" y="${pos}">${k ? "変更後" : "変更前"}</text>
<text x="877" y="${pos+24}" class="value" color="${colors[k]}">${run.at(-1)[col].toFixed(1)} MB</text>`);
  });
}
plot.push('<text x="32" y="735">右側は最後の観測値。各グラフの目盛りは異なります。圧縮履歴はプロセスのメモリと重複します。</text></svg>');
writeFileSync(output, plot.join("\n") + "\n", {flag: "wx"});
