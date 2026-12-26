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

const root = process.env.DRAWPILE_WEB_DIST ?? fileURLToPath(new URL("../../src/web/dist/", import.meta.url));
const legacy = process.argv.includes("--legacy");
const layered = process.argv.includes("--ora");
const { server, url, hashes } = await serve(root);
const results = [];
let browser;
let visiblePng;

// Keep Node 20 support (node:zlib.crc32 arrived in Node 22).
function crc32(bytes) {
  let crc = -1;
  for (const byte of bytes) {
    crc ^= byte;
    for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
  }
  return ~crc >>> 0;
}

// Only our own stored ZIP32 output is accepted. Never extract paths to disk.
async function checkOra(page, data) {
  const entries = new Map();
  let offset = 0;
  while (data.readUInt32LE(offset) === 0x04034b50) {
    assert.equal(data.readUInt16LE(offset + 8), 0);
    const size = data.readUInt32LE(offset + 18);
    const endName = offset + 30 + data.readUInt16LE(offset + 26);
    const name = data.toString("utf8", offset + 30, endName);
    const start = endName + data.readUInt16LE(offset + 28);
    const bytes = data.subarray(start, start + size);
    assert.equal(bytes.length, size);
    assert.equal(crc32(bytes), data.readUInt32LE(offset + 14), name);
    assert(!entries.has(name));
    entries.set(name, bytes);
    offset = start + size;
  }
  assert.equal(data.readUInt32LE(offset), 0x02014b50);
  assert.equal(data.readUInt32LE(data.length - 22), 0x06054b50);
  assert.equal(data.readUInt32LE(data.length - 6), offset);
  assert.equal(data.readUInt16LE(data.length - 12), entries.size);
  assert.equal(entries.keys().next().value, "mimetype");
  assert.equal(entries.get("mimetype").toString(), "image/openraster");
  assert(entries.get("mergedimage.png").equals(visiblePng), "hidden layer changed composite");
  const thumbnail = PNG.sync.read(entries.get("Thumbnails/thumbnail.png"));
  assert.deepEqual([thumbnail.width, thumbnail.height], [256, 256]);
  const layers = await page.evaluate(xml => {
    const doc = new DOMParser().parseFromString(xml, "application/xml");
    return Array.from(doc.querySelectorAll("image > stack > layer"), layer =>
      Object.fromEntries(Array.from(layer.attributes, attr => [attr.name, attr.value])));
  }, entries.get("stack.xml").toString());
  assert.equal(layers.length, 3);
  assert.equal(layers[0].visibility, "hidden");
  assert.equal(layers[1].visibility, "visible");
  assert.equal(layers[2].src, "data/background.png");
  assert(entries.has(layers[2].src));
  const hidden = PNG.sync.read(entries.get(layers[0].src));
  assert.deepEqual([hidden.width, hidden.height], [2048, 2048]);
  assert(hidden.data.some((v, i) => i % 4 === 3 && v), "hidden stroke was discarded");
  const visible = PNG.sync.read(entries.get(layers[1].src));
  assert(visible.width * visible.height * 4 <= 256 * 1024);
  assert(visible.data.some((v, i) => i % 4 === 3 && v), "missing small stroke");
}

async function exportImage(page, key, extension, mode, duringExport) {
  await page.keyboard.press("p");
  await page.keyboard.press(key);
  await page.evaluate(async blocked => {
    window.blockWorker = blocked;
    window.workerReplies = 0;
    window.initialBytes = window.benchmarkMemory.buffer.byteLength;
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
      initialBytes,
      workerReplies,
      busy: document.body.hasAttribute("data-exporting"),
    };
  });
  assert.equal(metrics.busy, false);
  const expected = extension === "ora" ? 2 : 1; // large layer plus previews
  assert.equal(metrics.workerReplies, mode === "worker" || mode === "concurrent" ? expected : 0, "expected export path");
  assert.equal(download.suggestedFilename(), "drawpile." + extension);
  const data = readFileSync(await download.path());
  if (extension === "png") {
    visiblePng = data;
    const { width, height, data: rgba } = PNG.sync.read(data);
    assert.equal(width, 2048);
    assert.equal(height, 2048);
    assert(rgba.some(v => v !== 255), "missing test stroke");
  }
  if (extension === "ora") await checkOra(page, data);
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
  await page.mouse.move(layered ? 285 : 630, layered ? 320 : 430, { steps: 20 });
  await page.mouse.up();
  const formats = layered ? [["1", "png"]] : [["2", "jpg"], ["3", "webp"], ["1", "png"]];
  const reference = new Map();
  for (const [key, ext] of formats) {
    reference.set(ext, await exportImage(page, key, ext, legacy ? "legacy" : "worker"));
  }
  if (layered) {
    await page.mouse.click(1250, 68);
    await page.mouse.move(94, 76);
    await page.mouse.down();
    await page.mouse.move(786, 768, { steps: 24 });
    await page.mouse.up();
    await page.mouse.click(1080, 255);
    const archive = await exportImage(page, "4", "ora", "worker");
    assert.equal(await exportImage(page, "4", "ora", "blocked"), archive, "ORA fallback bytes");
  } else if (!legacy) {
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
