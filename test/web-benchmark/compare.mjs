// SPDX-License-Identifier: GPL-3.0-or-later
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { PNG } from "pngjs";

const [base, candidate] = process.argv.slice(2);
if (!base || !candidate) throw new Error("Usage: node compare.mjs BASE_RESULTS CANDIDATE_RESULTS");

function read(dir) {
  const report = JSON.parse(readFileSync(join(dir, "report.json")));
  if (report.runs.length !== Number(report.options.runs) || !report.summary.strokeMs) {
    throw new Error("Expected a complete result with strokes: " + dir);
  }
  const { startX, strokeLength } = report.stroke ?? { startX: 430, strokeLength: 384 };
  const ink = report.runs.map((run, index) => {
    const image = PNG.sync.read(readFileSync(join(dir, (index + 1) + "-after.png")));
    let total = 0;
    for (const stroke of run.strokes) {
      // Use the middle of each stroke, away from the pointer and the end caps.
      for (let x = startX + 30; x < startX + strokeLength - 30; x++) {
        for (let y = stroke.y - 4; y <= stroke.y + 4; y++) {
          total += (255 - image.data[(y * image.width + x) * 4]) / 255;
        }
      }
    }
    return total / ((strokeLength - 60) * run.strokes.length);
  });
  const meanInk = ink.reduce((sum, value) => sum + value, 0) / ink.length;
  return { report, meanInk };
}

const a = read(base);
const b = read(candidate);
for (const name of ["network", "viewport", "browser"]) {
  if (JSON.stringify(a.report[name]) !== JSON.stringify(b.report[name])) {
    throw new Error("Different benchmark settings: " + name);
  }
}
if (!!a.report.options.headed !== !!b.report.options.headed || a.report.runs.length !== b.report.runs.length) {
  throw new Error("Different browser modes or run counts");
}
const comparison = [];
function compare(metric, first, second) {
  comparison.push({ metric, baseline: first, candidate: second, change: ((second / first - 1) * 100).toFixed(1) + "%" });
}
for (const name of ["canvasMs", "strokeMs", "transferBytes", "startupWasmBytes", "finalWasmBytes", "finalJsHeapBytes"]) {
  const first = a.report.summary[name];
  const second = b.report.summary[name];
  compare(name + " median", first.median, second.median);
  if (name.endsWith("Ms")) compare(name + " p95", first.p95, second.p95);
}
compare("mean ink coverage (px)", +a.meanInk.toFixed(4), +b.meanInk.toFixed(4));
console.table(comparison);
