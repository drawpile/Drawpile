// SPDX-License-Identifier: GPL-3.0-or-later
import { mkdir, writeFile } from "node:fs/promises";
import { parseArgs } from "node:util";
import { resolve, join } from "node:path";
import { chromium } from "playwright-core";
import { serve } from "./server.mjs";
import { draw, startX, strokeLength } from "./stroke.mjs";

const { values: options } = parseArgs({ options: {
  build: { type: "string" },
  runs: { type: "string", default: "5" },
  network: { type: "string", default: "limited" },
  channel: { type: "string", default: "chrome" },
  headed: { type: "boolean" },
  "startup-only": { type: "boolean" },
} });
const count = Number(options.runs);
if (!options.build || !Number.isSafeInteger(count) || count < 1 ||
    !["limited", "local"].includes(options.network)) {
  throw new Error("Usage: npm run benchmark -- --build PATH [--runs 5] [--network limited|local]");
}

const viewport = { width: 1280, height: 800 };
const network = options.network === "limited" ? {
  offline: false, latency: 40, downloadThroughput: 6 * 1024 ** 2, uploadThroughput: 6 * 1024 ** 2,
} : null;
const output = join("results", new Date().toISOString().replaceAll(":", "-"));
const build = resolve(options.build);
const round = value => Math.round(value * 100) / 100;

function summarize(values) {
  const sorted = [...values].sort((a, b) => a - b);
  const mid = Math.floor(sorted.length / 2);
  return {
    median: round(sorted.length % 2 ? sorted[mid] : (sorted[mid - 1] + sorted[mid]) / 2),
    p95: round(sorted[Math.ceil(sorted.length * 0.95) - 1]),
  };
}

// Install before the startup button is clicked. Keep the production loader and
// drawing code intact, but open a known document instead of the welcome dialog.
function instrument(client) {
  const load = window.qtLoad;
  if (client === "qt") {
    window.qtLoad = function (config) {
      config.arguments = ["--blank", "2048x2048xFFFFFF"];
      window.benchmarkMemory = config.wasmMemory;
      return load(config);
    };
  }
  document.querySelector("#startup > button").addEventListener("click", () => {
    const start = performance.now();
    function check() {
      const root = client === "qt"
        ? document.querySelector("#qt-shadow-container")?.shadowRoot
        : document.querySelector("body[data-ready]");
      const visible = root && [...root.querySelectorAll("canvas")].some(canvas =>
        canvas.clientWidth > 0 && canvas.clientHeight > 0 && canvas.checkVisibility());
      if (visible) {
        window.canvasMs = performance.now() - start;
      } else {
        requestAnimationFrame(check);
      }
    }
    requestAnimationFrame(check);
  }, { once: true, capture: true });
}

async function run(browser, url, client, index) {
  const context = await browser.newContext({ viewport, deviceScaleFactor: 1, locale: "en-US" });
  const page = await context.newPage();
  page.setDefaultTimeout(60000);
  page.on("pageerror", error => console.error(error.message));
  page.on("console", msg => {
    if (msg.type() === "error" && !msg.text().includes("Update check blocked")) {
      console.error(msg.text().slice(0, 300));
    }
  });
  try {
    const cdp = await context.newCDPSession(page);
    await cdp.send("Network.enable");
    await cdp.send("Network.setCacheDisabled", { cacheDisabled: true });
    if (network) await cdp.send("Network.emulateNetworkConditions", network);
    await page.goto(url + "?standalone=1&blockupdatecheck=1");
    if (!await page.evaluate(() => crossOriginIsolated)) throw new Error("COOP/COEP required");
    const button = page.locator("#startup > button").first();
    await button.waitFor();
    await page.evaluate(instrument, client);
    await button.click();
    await page.waitForFunction(() => window.canvasMs !== undefined);
    const files = client === "qt"
      ? ["init.js", "drawpile.js", "drawpile.wasm", "assets.bundle"]
      : ["drawpile.js", "drawpile_bg.wasm"];
    const startup = await page.evaluate(files => ({
      commit: document.documentElement.dataset.commit,
      canvasMs: window.canvasMs,
      resources: performance.getEntriesByType("resource")
        .filter(entry => files.includes(new URL(entry.name).pathname.slice(1)))
        .map(entry => ({
          name: new URL(entry.name).pathname.slice(1),
          bytes: entry.transferSize,
          durationMs: entry.duration,
        })),
    }), files);
    if (new Set(startup.resources.map(file => file.name)).size !== files.length) {
      throw new Error("Missing startup resource timing entries");
    }
    const before = await page.screenshot({ path: join(output, index + "-before.png") });
    const memory = async () => ({
      wasmBytes: await page.evaluate(() => window.benchmarkMemory.buffer.byteLength),
      jsHeapBytes: (await cdp.send("Runtime.getHeapUsage")).usedSize,
    });
    const startupMemory = await memory();
    const strokes = options["startup-only"] ? [] : await draw(page, cdp, before);
    if (strokes.length) await page.screenshot({ path: join(output, index + "-after.png") });
    const finalMemory = await memory();
    return { ...startup, startupMemory, finalMemory, strokes,
      transferBytes: startup.resources.reduce((sum, file) => sum + file.bytes, 0) };
  } catch (error) {
    await page.screenshot({ path: join(output, index + "-failed.png"), timeout: 3000 }).catch(() => {});
    throw error;
  } finally {
    await context.close();
  }
}

await mkdir(output, { recursive: true });
const { server, hashes, url, client } = await serve(build);
const runs = [];
try {
  const report = { build, client, hashes, viewport, options, network, runs, stroke: { startX, strokeLength } };
  for (let index = 1; index <= count; index++) {
    const browser = await chromium.launch({ channel: options.channel, headless: !options.headed });
    try {
      report.browser = browser.version();
      const result = await run(browser, url, client, index);
      runs.push(result);
      console.log(index, round(result.canvasMs), "ms", result.transferBytes, "bytes");
      report.summary = {
        canvasMs: summarize(runs.map(r => r.canvasMs)),
        transferBytes: summarize(runs.map(r => r.transferBytes)),
        startupWasmBytes: summarize(runs.map(r => r.startupMemory.wasmBytes)),
        startupJsHeapBytes: summarize(runs.map(r => r.startupMemory.jsHeapBytes)),
        finalWasmBytes: summarize(runs.map(r => r.finalMemory.wasmBytes)),
        finalJsHeapBytes: summarize(runs.map(r => r.finalMemory.jsHeapBytes)),
      };
      const latencies = runs.flatMap(r => r.strokes.map(s => s.latencyMs));
      if (latencies.length) report.summary.strokeMs = summarize(latencies);
      await writeFile(join(output, "report.json"), JSON.stringify(report, null, 2) + "\n");
    } finally {
      await browser.close();
    }
  }
  console.log(report.summary, output);
} finally {
  server.close();
}
