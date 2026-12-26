// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the Rust encoders through the actual GPUI dialog and download.
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { mkdirSync, mkdtempSync, readFileSync, writeFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { join } from "node:path";
import { chromium } from "playwright-core";
import { PNG } from "pngjs";
import { serve } from "./server.mjs";

const root = fileURLToPath(new URL("../../src/web/dist/", import.meta.url));
const legacy = process.argv.includes("--legacy");
const { server, url, hashes } = await serve(root);
const results = [];
let browser;

async function exportImage(page, key, extension, mode, duringExport) {
  await page.keyboard.press("p");
  await page.keyboard.press(key);
  await page.evaluate(async blocked => {
    window.blockWorker = blocked;
    window.workerReplies = 0;
    await new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    window.frameTimes = [performance.now()];
    window.running = true;
    requestAnimationFrame(function tick() {
      frameTimes.push(performance.now());
      if (running) requestAnimationFrame(tick);
    });
  }, mode === "blocked");
  const pending = page.waitForEvent("download");
  const start = performance.now();
  await page.keyboard.press("Enter");
  if (duringExport) await duringExport();
  const download = await pending;
  const ms = performance.now() - start;
  const metrics = await page.evaluate(async () => {
    await new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    window.running = false;
    const gaps = frameTimes.slice(1).map((t, i) => t - frameTimes[i]);
    return {
      maxGapMs: Math.max(...gaps),
      stalls: gaps.filter(t => t >= 50).length,
      wasmBytes: window.benchmarkMemory.buffer.byteLength,
      workerReplies,
      busy: document.body.hasAttribute("data-exporting"),
    };
  });
  assert.equal(metrics.busy, false);
  assert.equal(metrics.workerReplies, mode === "worker" || mode === "concurrent" ? 1 : 0, "expected export path");
  assert.equal(download.suggestedFilename(), "drawpile." + extension);
  const data = readFileSync(await download.path());
  if (extension === "png") {
    const { width, height, data: rgba } = PNG.sync.read(data);
    assert.equal(width, 2048);
    assert.equal(height, 2048);
    assert(rgba.some(v => v !== 255), "missing test stroke");
  }
  const sha256 = createHash("sha256").update(data).digest("hex");
  const result = { mode, extension, ms, ...metrics, bytes: data.length, sha256 };
  results.push(result);
  console.log(JSON.stringify(result));
  return sha256;
}

try {
  browser = await chromium.launch({ channel: "chrome" });
  const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  const errors = [];
  page.on("pageerror", e => errors.push(e.message));
  page.on("dialog", dialog => { errors.push(dialog.message()); void dialog.dismiss(); });
  page.setDefaultTimeout(10000);
  await page.addInitScript(() => {
    window.Worker = class extends Worker {
      constructor(source, options) {
        const exporting = String(source).endsWith("export-worker.js");
        if (exporting && window.blockWorker) throw new Error("Module worker blocked for test");
        super(source, options);
        if (exporting) {
          this.addEventListener("message", () => { window.workerReplies++; });
          if (window.holdExport) {
            this.postMessage = (...args) => {
              window.releaseExport = () => super.postMessage(...args);
            };
          }
        }
      }
    };
  });
  await page.goto(url);
  await page.locator("#startup button").first().click();
  await page.waitForSelector("body[data-ready]");
  await page.mouse.move(250, 300);
  await page.mouse.down();
  await page.mouse.move(630, 430, { steps: 20 });
  await page.mouse.up();
  const formats = [["2", "jpg"], ["3", "webp"], ["1", "png"]];
  const reference = new Map();
  for (const [key, ext] of formats) {
    reference.set(ext, await exportImage(page, key, ext, legacy ? "legacy" : "worker"));
  }
  if (!legacy) {
    for (const [key, ext] of formats) {
      const digest = await exportImage(page, key, ext, "blocked");
      assert.equal(digest, reference.get(ext), ext + " fallback bytes");
    }
    await page.evaluate(() => { window.holdExport = true; });
    const snapshot = await exportImage(page, "1", "png", "concurrent", async () => {
      await page.waitForFunction(() => !!window.releaseExport);
      await page.locator("#export-status").waitFor({ state: "visible" });
      await page.mouse.move(240, 250);
      await page.mouse.down();
      await page.mouse.move(625, 240, {steps: 12});
      await page.mouse.up();
      await page.evaluate(() => {
        window.holdExport = false;
        window.releaseExport();
        delete window.releaseExport;
      });
    });
    assert.equal(snapshot, reference.get("png"), "export kept the original image");
    assert.notEqual(await exportImage(page, "1", "png", "worker"), snapshot,
      "drawing must remain editable during export");
  }
  assert.deepEqual(errors, []);
  mkdirSync("results", {recursive: true});
  const out = mkdtempSync("results/export-");
  writeFileSync(join(out, "metrics.json"), JSON.stringify({browser: browser.version(), hashes, results}, null, 2));
  console.log(out);
} finally {
  await browser?.close();
  server.close();
}
