// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import { spawn, execFileSync } from "node:child_process";
import { createHash, randomUUID, randomBytes } from "node:crypto";
import { once } from "node:events";
import { monitorEventLoopDelay } from "node:perf_hooks";
import { createInterface } from "node:readline";
import { appendFileSync, copyFileSync, mkdirSync, mkdtempSync, readFileSync, writeFileSync } from "node:fs";
import { availableParallelism, cpus } from "node:os";
import { resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";
import { fileURLToPath } from "node:url";
import { chromium } from "playwright-core";
import { PNG } from "pngjs";
import { monitorMemory } from "./server-memory.mjs";
import { browserMemory } from "./browser-memory.mjs";
import { profileWebGL } from "./gl-profile.mjs";
import { startJoinProbe, joinTimeline } from "./join-probe.mjs";
import { startPresentation } from "./presentation.mjs";
import { frameCounts } from "./frame-pauses.mjs";

const glProfile = process.env.DRAWPILE_PROFILE_GL === "1";
const profileAck = process.env.DRAWPILE_PROFILE_ACK === "1";
const commits = [];
const echoes = profileAck ? new Float64Array(1048576) : null;
const glOptions = {split: process.env.DRAWPILE_GL_SPLIT === "1",
  ...(process.env.DRAWPILE_GL_ALPHA != null && {alpha: process.env.DRAWPILE_GL_ALPHA === "1"}),
  period: Number(process.env.DRAWPILE_GL_PERIOD ?? 31)};
assert(Number.isSafeInteger(glOptions.period) && glOptions.period > 0);
const diskProfile = process.env.DRAWPILE_DISK_PROFILE === "1";
const testCacheExpiry = process.env.DRAWPILE_TEST_CACHE_EXPIRY === "1";
const sizes = process.argv.slice(2).map(Number);
assert(!profileAck || sizes.length === 1, "ACK profiling needs a single writer count");
if (!sizes.length) sizes.push(8, 32, 64, 128);
const cycles = Number(process.env.DRAWPILE_LOAD_CYCLES ?? 1);
const stressUndo = process.env.DRAWPILE_LOAD_UNDO === "1";
const activePen = process.env.DRAWPILE_LOAD_PEN === "1";
// Nine layers at peak belong to the editor, including its temporary copy.
assert(sizes.every(n => Number.isInteger(n) && n >= 1 && n + 9 + Number(activePen) <= 255));
const pattern = process.env.DRAWPILE_LOAD_PATTERN ?? "sweep";
assert(["sweep", "sketch"].includes(pattern));
assert(Number.isInteger(cycles) && cycles > 0);
const ticks = 60 * cycles, interval = Number(process.env.DRAWPILE_LOAD_INTERVAL_MS ?? 100);
assert(Number.isInteger(interval) && interval >= 100 && interval <= 1000
  && 6000 % interval === 0 && (ticks * interval) % 6000 === 0,
  "Choose 100–1000 ms dividing 6000 evenly and a whole number of 6 s windows");
const windowTicks = 6000 / interval;
const joinSeconds = Number(process.env.DRAWPILE_LOAD_JOIN_SECONDS ?? 0);
const joinProcess = process.env.DRAWPILE_LOAD_JOIN_PROCESS ?? "shared";
assert(!diskProfile || (sizes.length === 1 && joinProcess === "tab" && joinSeconds > 0),
  "Use one workload and a same-profile tab join for the disk profile");
assert(["shared", "separate", "tab", "prepared"].includes(joinProcess)
  && (joinSeconds || joinProcess === "shared"), "Choose shared, separate, tab or prepared for a live join");
const graphics = process.env.DRAWPILE_LOAD_GRAPHICS ?? "default";
const joinGraphics = process.env.DRAWPILE_LOAD_JOIN_GRAPHICS ?? graphics;
for (const mode of [graphics, joinGraphics]) {
  assert(["default", "auto", "webgl2", "select-webgl2"].includes(mode), "Choose default, auto, webgl2 or select-webgl2");
}
assert(joinSeconds || graphics === joinGraphics, "Join graphics override requires a live join");
const joinTick = Math.ceil(joinSeconds * 1000 / interval);
assert(Number.isSafeInteger(joinSeconds) && joinSeconds >= 0
  && (!joinSeconds || joinTick + windowTicks <= ticks),
  "Choose an integer join time in seconds leaving at least 6 s of drawing");
// The default pen stays on the frame clock. A timer-driven raw pen can
// exercise browser input while a new tab suppresses frame callbacks.
const rawPen = process.env.DRAWPILE_LOAD_RAW_PEN === "1";
const rawInterval = Number(process.env.DRAWPILE_RAW_INTERVAL_MS ?? 16);
assert([8,16].includes(rawInterval), "Choose 8 or 16 ms for raw pen sampling");
assert(!rawPen || activePen, "Raw input requires DRAWPILE_LOAD_PEN=1");
const penBudget = activePen ? 1 + Math.ceil(ticks * interval * 80 / 1000) : 0;
assert(sizes.every(n => n * (ticks + 1) + 13 * cycles + 3 + penBudget <= 1048576), "Workload exceeds the room history limit");
const dir = process.env.DRAWPILE_WEB_ROOT ? resolve(process.env.DRAWPILE_WEB_ROOT)
  : fileURLToPath(new URL("../../src/web/", import.meta.url));
mkdirSync("results", { recursive: true });
const out = resolve(mkdtempSync("results/load-"));
const replaySource = process.env.DRAWPILE_REPLAY_SOURCE;
const projectSource = process.env.DRAWPILE_PROJECT_SOURCE;
assert(!joinSeconds || (!projectSource && !replaySource), "Joining during drawing requires a live run");
assert(!projectSource || (!replaySource && /^load-[a-zA-Z0-9_-]+$/.test(projectSource)),
  "Expected one saved project directory and no room replay");
let fixture;
if (replaySource) {
  assert(/^load-[a-zA-Z0-9_-]+$/.test(replaySource), "Expected a results directory name");
  const source = resolve("results", replaySource);
  const report = JSON.parse(readFileSync(resolve(source, "report.json"), "utf8"));
  const run = report.runs.find(run => run.writers === sizes[0]);
  assert(run && sizes.length === 1, "Choose a single writer count from the saved run");
  const room = process.env.DRAWPILE_REPLAY_ROOM ?? run.room;
  assert(/^[a-f0-9-]{36}$/.test(room), "Supply DRAWPILE_REPLAY_ROOM for older reports");
  fixture = { room, minimum: run.batches };
  copyFileSync(resolve(source, "rooms.redb"), resolve(out, "rooms.redb"));
}
const executable = process.env.DRAWPILE_SERVER || "target/release/server";
const binary = process.platform === "win32" && !/\.exe$/i.test(executable) ? executable + ".exe" : executable;
function fingerprint(path) {
  try {
    return createHash("sha256").update(readFileSync(resolve(dir, path))).digest("hex");
  } catch {
    return null;
  }
}
const metadata = {
  glProfile, glOptions, diskProfile, testCacheExpiry, profileAck,
  started: new Date().toISOString(), node: process.version, platform: process.platform,
  serverSha256: fingerprint(binary), wasmSha256: fingerprint("dist/drawpile_bg.wasm"),
  glueSha256: fingerprint("dist/drawpile.js"),
  indexSha256: fingerprint("dist/index.html"), workerSha256: fingerprint("dist/export-worker.js"),
  historySha256: fingerprint("dist/history.js"),
  sizes, pattern, cycles, interval, stressUndo, activePen, rawPen, rawInterval,
  present: process.env.DRAWPILE_PRESENT === "1", joinSeconds, joinProcess, graphics, joinGraphics, replaySource, projectSource,
};
writeFileSync(resolve(out, "run.json"), JSON.stringify(metadata, null, 2));
const server = spawn(executable, [], {
  cwd: dir, env: { ...process.env, DRAWPILE_ADDR: "127.0.0.1:0", DRAWPILE_DB: resolve(out, "rooms.redb") },
  stdio: ["ignore", "pipe", "inherit"],
});

function summary(values) {
  const sorted = values.toSorted((a, b) => a - b);
  const q = p => Math.round(sorted[Math.ceil(p * sorted.length) - 1] * 100) / 100;
  return { median: q(.5), p95: q(.95), p99: q(.99), max: q(1) };
}

function resources() {
  const pid = server.pid;
  if (process.platform === "win32") {
    const result = execFileSync("powershell.exe", ["-NoProfile", "-NonInteractive", "-Command",
      `Get-Process -Id ${pid} | Select-Object CPU,WorkingSet64,PeakWorkingSet64 | ConvertTo-Json -Compress`]);
    const proc = JSON.parse(result);
    return { cpu: proc.CPU, rss: proc.WorkingSet64, peak: proc.PeakWorkingSet64, at: performance.now() };
  }
  const parts = execFileSync("ps", ["-p", String(pid), "-o", "time=,rss="], { encoding: "utf8" }).trim().split(/\s+/);
  const cpu = parts[0].split(":").reduce((s,v) => s * 60 + Number(v), 0);
  return { cpu, rss: Number(parts[1]) * 1024, at: performance.now() };
}

function edit(commands) {
  const data = Buffer.from(JSON.stringify(commands));
  const frame = Buffer.alloc(17 + data.length);
  data.copy(frame, 17);
  return frame;
}

function stroke(client, tick) {
  const frame = Buffer.alloc(33 + 6 * 12);
  frame[16] = 6 | (tick % 5 === 4 ? 128 : 0);
  frame.writeBigUInt64LE(BigInt(1000 + client), 17);
  frame.writeFloatLE(4 + client % 8, 25);
  frame.set([client * 71 % 255, client * 53 % 255, client * 17 % 255], 29);
  for (let i = 0; i < 6; i++) {
    const t = (tick % 5) * 6 + i;
    const line = Math.floor(tick / 5);
    let x = 16 + t * 65;
    let y = 24 + (client * 137 + line * 103) % 1920 + 20 * Math.sin(x / 160);
    if (pattern === "sketch") {
      // A 128x256 patch per writer, with curved strokes at 60 samples/s.
      const phase = line * .73 + client;
      x = (client % 16) * 128 + 64 + 54 * Math.sin(t / 11 + phase);
      y = (Math.floor(client / 16) % 8) * 256 + 128 + 110 * Math.cos(t / 19 - phase);
    }
    frame.writeFloatLE(x, 33 + i * 12);
    frame.writeFloatLE(y, 37 + i * 12);
    frame.writeFloatLE(.4 + i / 10, 41 + i * 12);
  }
  return frame;
}

const rect = (x, y, w, h) => ({ x, y, w, h });
const fill = (layer, color) => ({ Raster: [layer, { Fill: { x: 0, y: 0, color } }] });
const change = (layer, op) => ({ ChangeLayer: [layer, op] });
const transform = (layer, size) => ({ Raster: [layer, { Transform: {
  from: rect(0, 0, size, size), to: rect(256, 256, size, size), turns: 1, copy: true,
} }] });
const setup = [
  ...Array.from({ length: 7 }, (_, i) => ({ AddLayer: i + 1 })),
  fill(0, [238, 242, 255]),
  { Raster: [0, { Shape: { shape: "Rectangle", start: [64, 64], end: [1800, 1800],
    brush: { diameter: 8, color: [32, 67, 120], erase: false } } }] },
  change(2, { Blend: "Multiply" }), change(3, { Blend: "Screen" }),
];
const edits = new Map([
  [4, [fill(7, [196, 231, 255]), change(7, { Opacity: 25 })]],
  [9, [transform(0, 1024)]],
  [14, ["Undo"]], [19, ["Redo"]],
  [24, [change(7, { Duplicate: 8 }), change(8, { Opacity: 40 })]],
  [29, [change(8, { MergeDown: 7 })]],
  [34, [change(7, { Visible: false })]],
  [39, [transform(1, 512)]],
  [44, [change(2, { Opacity: 50 }), change(4, { Move: true })]],
  [49, [{ Raster: [3, { Delete: rect(128, 128, 512, 512) }] }]],
  [54, [change(7, { Visible: true })]],
  [59, [change(7, "Remove")]],
]);

async function waitFor(check, label, timeout = 45000) {
  const end = performance.now() + timeout;
  while (!check()) {
    if (performance.now() > end) throw new Error("Timed out: " + label);
    await sleep(10);
  }
}

async function connect(url, name, sent, latency) {
  const ws = new WebSocket(url.replace("http:", "ws:") + "/ws/" + name + "?epoch=0&offset=0",
    { headers: { Origin: url } });
  ws.binaryType = "arraybuffer";
  const peer = { ws, offset: 0, frames: 0, bytes: 0, id: 0, ready: false, hash: createHash("sha256") };
  let client;
  ws.onmessage = ({ data }) => {
    if (typeof data === "string") {
      client = BigInt(data.split(":")[0]);
      return;
    }
    const now = performance.now();
    const frame = Buffer.from(data);
    assert.equal(frame.readUInt32LE(8), peer.offset);
    peer.frames++;
    peer.bytes += frame.length;
    peer.ready = !!frame[12];
    for (let i = 13; i < frame.length;) {
      const length = frame.readUInt16LE(i);
      const part = frame.subarray(i + 2, i + 2 + length);
      peer.hash.update(part);
      const sender = part.readBigUInt64LE(0);
      const id = Number(part.readBigUInt64LE(8));
      if (sender === client) {
        const key = client + ":" + id;
        latency.push(now - sent.get(key));
        if (echoes) echoes[peer.offset] = latency.at(-1);
        sent.delete(key);
      }
      peer.offset++;
      i += 2 + length;
    }
  };
  peer.send = frame => {
    frame.writeBigUInt64LE(BigInt(client), 0);
    frame.writeBigUInt64LE(BigInt(++peer.id), 8);
    sent.set(client + ":" + peer.id, performance.now());
    ws.send(frame);
  };
  await once(ws, "open", { signal: AbortSignal.timeout(10000) });
  ws.send(randomBytes(32).toString("hex"));
  return peer;
}

async function prepareGraphics(page, preference = graphics) {
  if (glProfile) await page.addInitScript(profileWebGL, glOptions);
  await page.addInitScript(mode => {
    if (mode === "webgl2") Object.defineProperty(navigator, "gpu", { value: undefined });
    // Record which GPUI backend actually opened the drawing surface. Do not
    // acquire a new context just to probe for WebGPU support.
    const getContext = HTMLCanvasElement.prototype.getContext;
    HTMLCanvasElement.prototype.getContext = function (kind, ...args) {
      const result = getContext.call(this, kind, ...args);
      if (result && (kind === "webgpu" || kind === "webgl2")) {
        window.benchmarkRenderer = kind;
        window.firstContextMs ??= performance.now();
      }
      return result;
    };
  }, preference);
}

// V8 reports managed heap and external storage separately. The latter can
// overlap the WASM and history counters. Never sum all four or force GC.
async function heapUsage(session) {
  const { usedSize, totalSize, backingStorageSize } = await session.send("Runtime.getHeapUsage");
  return { usedSize, totalSize, backingStorageSize };
}

async function observe(browser, url, name, traceStartup = false, context = null, prepared = null) {
  const page = prepared ?? (context ? await context.newPage() : await browser.newPage({ viewport: { width: 1280, height: 800 } }));
  const preference = traceStartup ? joinGraphics : graphics;
  await prepareGraphics(page, preference);
  const errors = [];
  page.on("pageerror", error => errors.push(error.message));
  await page.addInitScript(collectPen => {
    const pending = new Map();
    let penClient;
    if (collectPen) window.penEchoes = [];
    const stats = window.stats = { offset: 0, ready: false, calls: [], gaps: [], longTasks: [], bytes: 0,
      replay: { frames: 0, packedFrames: 0, ms: 0, maxMs: 0 } };
    const decoder = new TextDecoder();
    // Count submitted payload bytes, separately from Private Bytes and
    // logical history. Include repeated writes, exclude IndexedDB metadata.
    const put = IDBObjectStore.prototype.put;
    stats.historyWrites = { logical: 0, stored: 0, records: 0, compressed: 0 };
    IDBObjectStore.prototype.put = function(value, ...args) {
      if (this.name === "pages" && this.transaction.db.name.startsWith("drawpile-scratch-")) {
        const w = stats.historyWrites;
        w.records++;
        if (Array.isArray(value)) {
          const bytes = value.reduce((sum, p) => sum + p.byteLength, 0);
          w.logical += bytes;
          w.stored += bytes;
        } else {
          w.compressed++;
          w.logical += value.sizes.reduce((sum, n) => sum + n, 0);
          w.stored += value.data.byteLength + value.sizes.byteLength;
        }
      }
      return put.call(this, value, ...args);
    };
    stats.edits = {};
    stats.sent = 0;
    new PerformanceObserver(list => {
      for (const task of list.getEntries()) stats.longTasks.push(task.duration);
    }).observe({ type: "longtask" });
    let last;
    function frame(now) {
      stats.probe?.raf();
      if (last && stats.recording) stats.gaps.push(now - last);
      if (last && !stats.joined && stats.clickedMs != null && now > stats.clickedMs) {
        stats.afterClickMaxGapMs = Math.max(stats.afterClickMaxGapMs ?? 0, now - Math.max(last, stats.clickedMs));
        if (document.body.hasAttribute("data-painting")) stats.paintFrames = (stats.paintFrames ?? 0) + 1;
      }
      if (last && !stats.joined && now - last > (stats.startupMaxGapMs ?? 0)) {
        stats.startupMaxGapMs = now - last;
        stats.longestStartupGap = [last, now];
      }
      if (last && stats.bytes && !stats.joined) {
        stats.syncMaxGapMs = Math.max(stats.syncMaxGapMs ?? 0, now - last);
      }
      last = now;
      requestAnimationFrame(frame);
    }
    requestAnimationFrame(frame);
    window.WebSocket = class extends WebSocket {
      send(data) {
        if (collectPen && stats.recording && typeof data !== "string") {
          const view = ArrayBuffer.isView(data)
            ? new DataView(data.buffer, data.byteOffset, data.byteLength) : new DataView(data);
          penClient = view.getBigUint64(0, true);
          pending.set(view.getBigUint64(8, true), performance.now());
        }
        super.send(data);
        if (typeof data !== "string") stats.sent++;
      }
      set onmessage(handler) {
        super.onmessage = event => {
          if (typeof event.data === "string") return handler.call(this, event);
          stats.probe?.socket();
          const start = performance.now();
          stats.firstBinaryMs ??= start;
          const data = new DataView(event.data);
          stats.bytes += data.byteLength;
          let offset = data.getUint32(8, true);
          if (data.getUint8(12) === 18) {
            stats.checkpoint ??= { offset, bytes: 0, dispatchMs: 0, parts: 0 };
            handler.call(this, event);
            const elapsed = performance.now() - start;
            if (data.getUint8(13) === 0) {
              stats.checkpoint.archiveBytes = data.getUint32(15, true);
              stats.checkpoint.firstPartMs = elapsed;
              stats.checkpoint.firstPartBytes = data.byteLength;
            }
            stats.checkpoint.bytes += data.byteLength;
            // The app can yield between parts. The handler measures only
            // synchronous dispatch, not deferred validation and replay.
            stats.checkpoint.dispatchMs += elapsed;
            stats.checkpoint.parts++;
            return;
          }
          const edits = new Set();
          const packed = data.getUint8(12) === 2;
          if (packed) {
            stats.replay.packedFrames++;
            offset += data.getUint16(13, true);
          }
          for (let i = 13; !packed && i < data.byteLength; i += 2 + data.getUint16(i, true)) {
            if (pending.size && data.getBigUint64(i + 2, true) === penClient) {
              const id = data.getBigUint64(i + 10, true);
              const sent = pending.get(id);
              if (pending.delete(id)) window.penEchoes.push([offset, start - sent]);
            }
            offset++;
            if (!stats.recording || data.getUint8(i + 18) !== 0) continue;
            const commands = JSON.parse(decoder.decode(new Uint8Array(event.data, i + 19, data.getUint16(i, true) - 17)));
            for (const cmd of commands) {
              if (typeof cmd === "string") edits.add(cmd);
              else if (cmd.ChangeLayer) edits.add(typeof cmd.ChangeLayer[1] === "string"
                ? cmd.ChangeLayer[1] : Object.keys(cmd.ChangeLayer[1])[0]);
              else if (cmd.Raster) edits.add(Object.keys(cmd.Raster[1])[0]);
            }
          }
          const apply = performance.now();
          handler.call(this, event);
          if (!stats.ready) {
            const ms = performance.now() - apply;
            stats.replay.frames++;
            stats.replay.ms += ms;
            stats.replay.maxMs = Math.max(ms, stats.replay.maxMs);
          }
          stats.offset = offset;
          // Ready marks the first arrival at the live edge. Later bursts
          // can span several frames; do not count those as initial replay.
          if (!stats.ready && data.getUint8(12) === 1) {
            stats.ready = true;
            stats.firstReady = { offset, bytes: stats.bytes, navigationMs: performance.now() };
          }
          if (stats.recording) {
            const elapsed = performance.now() - apply;
            stats.calls.push(elapsed);
            for (const name of edits) (stats.edits[name] ??= []).push(elapsed);
          }
        };
      }
    };
  }, profileAck && activePen);
  if (traceStartup) await page.addInitScript(() => {
    document.addEventListener("click", event => {
      if (event.target.closest("#startup button")) window.stats.clickedMs = performance.now();
    }, true);
  });
  const result = await join(page, url + "/?room=" + name, preference);
  const session = await page.context().newCDPSession(page);
  result.v8 = await heapUsage(session);
  await session.detach();
  return { page, errors, ...result };
}

async function chooseGraphics(page, preference = graphics) {
  if ((preference === "auto" || preference === "webgl2") && await page.locator('#renderer option[value="room"]').count()) {
    await page.locator("#renderer").selectOption("auto");
  }
  if (preference !== "select-webgl2") return;
  const selector = page.locator("#renderer");
  if (new URL(page.url()).searchParams.get("renderer") === "webgl2") {
    assert.equal(await selector.inputValue(), "webgl2", "reload should keep the selected renderer");
  } else {
    await selector.selectOption("webgl2");
  }
}

async function join(page, address, preference = graphics) {
  const start = performance.now();
  await page.goto(address);
  await chooseGraphics(page, preference);
  await page.locator("#startup button").click();
  await page.waitForFunction(() => window.stats.ready && document.body.hasAttribute("data-ready")
    && !document.body.matches("[data-catching-up],[data-draining]"), null, { timeout: 90000 });
  await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
  await page.waitForFunction(() => !document.body.hasAttribute("data-painting"));
  const joinMs = performance.now() - start;
  const metrics = await page.evaluate(() => {
    const { bytes, checkpoint, firstReady, offset, replay } = window.stats;
    window.stats.joined = true;
    const wasmRequests = performance.getEntriesByType("resource")
      .filter(entry => new URL(entry.name).pathname.endsWith("/drawpile_bg.wasm"))
      .map(({transferSize, encodedBodySize}) => ({transferSize, encodedBodySize}));
    return { bytes, checkpoint, firstReady, offset, replay, startupMaxGapMs: window.stats.startupMaxGapMs,
      wasmRequests, syncMaxGapMs: window.stats.syncMaxGapMs,
      startup: {
        runtimeMs: performance.getEntriesByName("drawpile-runtime-ready")[0]?.startTime,
        contextMs: window.firstContextMs,
        deviceMs: performance.getEntriesByName("drawpile-device-ready")[0]?.startTime,
        pipelinesMs: performance.getEntriesByName("drawpile-pipelines-ready")[0]?.startTime,
        pipelineStarts: performance.getEntriesByType("mark")
          .filter(e => e.name.startsWith("drawpile-pipeline-"))
          .map(e => [e.name.slice("drawpile-pipeline-".length), e.startTime]),
        windowMs: performance.getEntriesByName("drawpile-window-ready")[0]?.startTime,
        firstBinaryMs: window.stats.firstBinaryMs,
        afterClickMaxGapMs: window.stats.afterClickMaxGapMs,
        paintFrames: window.stats.paintFrames ?? 0,
        longestGap: window.stats.longestStartupGap,
      },
      renderer: window.benchmarkRenderer, wasmBytes: window.benchmarkMemory.buffer.byteLength,
      historyBufferBytes: window.benchmarkHistoryBytes?.(),
      historyAllocatedBytes: window.benchmarkHistoryAllocated?.(),
      ...(window.stats.clickedMs != null && { navigationEpochMs: performance.timeOrigin, clickedMs: window.stats.clickedMs }) };
  });
  if (preference !== "auto") assert.equal(metrics.renderer, "webgl2", "Chrome did not exercise GPUI WebGL2");
  if (preference === "select-webgl2") assert.equal(new URL(page.url()).searchParams.get("renderer"), "webgl2");
  return { joinMs, ...metrics };
}

// The sending loop must continue on its own schedule while the additional
// browser starts, catches up, and renders its first complete canvas.
async function joinWhileDrawing(browser, url, name, live, latency, start, prepared) {
  const finish = await startPresentation(live.page);
  const beganMs = performance.now() - start;
  await live.page.evaluate(startJoinProbe);
  const from = await live.page.evaluate(() => {
    const s = window.stats;
    return { offset: s.offset, frames: s.gaps.length, calls: s.calls.length,
      tasks: s.longTasks.length, sent: s.sent,
      edits: Object.fromEntries(Object.entries(s.edits).map(([name, calls]) => [name, calls.length])) };
  });
  const ackStart = latency.length;
  const memoryBefore = memory.read();
  const context = joinProcess === "tab" ? live.page.context() : null;
  const { page, errors, navigationEpochMs, clickedMs, ...metrics } = await observe(browser, url, name, true, context, prepared);
  assert(Number.isFinite(clickedMs), "missing startup click time");
  const readyMs = performance.now() - start;
  const memoryAfter = memory.read();
  const acks = latency.slice(ackStart);
  const during = await live.page.evaluate(from => {
    const s = window.stats;
    return { offset: s.offset, probe: s.probe.finish(), gaps: s.gaps.slice(from.frames), calls: s.calls.slice(from.calls),
      edits: Object.entries(s.edits).map(([name, calls]) => [name, calls.slice(from.edits[name] ?? 0)]),
      tasks: s.longTasks.length - from.tasks, sent: s.sent - from.sent };
  }, from);
  assert(metrics.firstReady.offset >= from.offset, "observer reached a stale prefix");
  assert(during.offset > from.offset && acks.length, "writers made no progress while joining");
  const report = { ...metrics, joinProcess, beganMs, readyMs, memoryBefore, memoryAfter,
    incumbent: { renderer: live.renderer, from: from.offset, through: during.offset, sent: during.sent,
      timeline: joinTimeline(during.probe, navigationEpochMs, clickedMs, metrics.firstReady.navigationMs),
      frames: during.gaps.length, frameCounts: frameCounts(during.gaps),
      frameGapMs: during.gaps.length ? summary(during.gaps) : null,
      syncMs: during.calls.length ? summary(during.calls) : null, longTasks: during.tasks,
      editMs: Object.fromEntries(during.edits.filter(([, v]) => v.length)
        .map(([name, v]) => [name, { count: v.length, ...summary(v) }])),
      acknowledgements: acks.length, ackMs: summary(acks) } };
  if (activePen) assert(during.sent > 0, "incumbent pen stopped sending during join");
  return { page, errors, report, decode: finish && await finish() };
}

async function exportPng({page, localMode = false}) {
  const download = page.waitForEvent("download");
  await page.mouse.click(localMode ? 140 : 80, 22);
  const chunks = [];
  for await (const data of await (await download).createReadStream()) chunks.push(data);
  return Buffer.concat(chunks);
}

async function projectRoundTrip(browser, url, page, png, mode) {
  const start = performance.now();
  const download = page.waitForEvent("download");
  await page.mouse.click(28, 22);
  const path = resolve(out, mode + ".dpr");
  await (await download).saveAs(path);
  const saveMs = performance.now() - start;
  const saveWasm = await page.evaluate(() => window.benchmarkMemory.buffer.byteLength);
  return { saveMs, saveWasm, ...await openProject(browser, url, path, png, mode) };
}

async function openProject(browser, url, path, png, mode) {
  const data = readFileSync(path);
  assert.equal(data.subarray(0, 4).toString(), "DPR3");
  const local = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  await prepareGraphics(local);
  const issues = [];
  local.on("pageerror", error => issues.push(error.message));
  local.on("dialog", dialog => { issues.push(dialog.message()); void dialog.dismiss(); });
  await local.goto(url);
  await chooseGraphics(local);
  await local.locator("#startup button").first().click();
  await local.waitForSelector("body[data-ready]");
  const renderer = await local.evaluate(() => window.benchmarkRenderer);
  // The app default only forces WebGL2 inside a shared room.
  if (["select-webgl2", "webgl2"].includes(graphics)) assert.equal(renderer, "webgl2");
  const warmup = await local.evaluate(() => new Promise(resolve => {
    const start = performance.now();
    window.openGaps = [];
    const startup = [];
    let last;
    requestAnimationFrame(function frame(now) {
      if (startup.length < 5) {
        startup.push(performance.now() - start);
        if (startup.length === 5) resolve({ firstFrameMs: startup[0], startupFramesMs: startup });
      } else {
        window.openGaps.push(now - last);
      }
      last = now;
      requestAnimationFrame(frame);
    });
    new MutationObserver(() => { window.loadStarted = true; })
      .observe(document.body, { attributes: true, attributeFilter: ["data-loading"] });
  }));
  const begin = performance.now();
  await local.locator("#project-file").setInputFiles(path);
  await local.waitForFunction(() => window.loadStarted && !document.body.hasAttribute("data-loading"));
  await local.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
  await local.waitForFunction(() => !document.body.hasAttribute("data-painting"));
  const openMs = performance.now() - begin;
  const historyUsage = () => local.evaluate(() => ({
    payload: window.benchmarkHistoryBytes?.(), allocated: window.benchmarkHistoryAllocated?.(),
  }));
  const retained = await historyUsage();
  if (retained.allocated != null) assert(retained.allocated >= retained.payload);
  const {openWasm, gaps} = await local.evaluate(() => ({
    openWasm: window.benchmarkMemory.buffer.byteLength, gaps: window.openGaps,
  }));
  const frameGapMs = summary(gaps);
  const reload = local.waitForEvent("download");
  const beforeSave = performance.now();
  await local.mouse.click(84, 22);
  const saved = await reload;
  const resaveMs = performance.now() - beforeSave;
  const resaveWasm = await local.evaluate(() => window.benchmarkMemory.buffer.byteLength);
  assert(readFileSync(await saved.path()).equals(data), "local save must preserve DPR3 bytes");
  assert.deepEqual(issues, []);
  const actual = createHash("sha256").update(await exportPng({page: local, localMode: true})).digest("hex");
  assert.equal(actual, png, "project must restore every room pixel");
  if (mode === "checkpoint") {
    await local.locator("#project-file").setInputFiles(path);
    await local.locator("#load-status").filter({ hasText: "%" }).waitFor({ state: "visible" });
    await local.locator("#cancel-load").click();
    await local.waitForFunction(() => !document.body.hasAttribute("data-loading"));
    assert.deepEqual(await historyUsage(), retained,
      "cancelled import must release its temporary history");
    const kept = createHash("sha256").update(await exportPng({page: local, localMode: true})).digest("hex");
    assert.equal(kept, png, "cancel must leave the current project untouched");
    assert.deepEqual(issues, []);
  }
  await local.close();
  return { bytes: data.length, renderer, ...warmup, openMs, openWasm, frameGapMs, maxGapMs: frameGapMs.max,
    frames: gaps.length, stalls: gaps.filter(ms => ms >= 50).length, resaveMs, resaveWasm };
}

// Reuse one immutable workload, including the validation edits after the live run.
// First render without snapshots to get an independent pixel reference.
async function replayRoom(browser, url, { room, minimum }) {
  const runs = [];
  const projects = process.env.DRAWPILE_REPLAY_PROJECT === "1";
  for (const mode of projects ? ["packed-log", "checkpoint"] : ["log", "packed-log", "checkpoint"]) {
    const { page, errors, ...metrics } = await observe(browser, url,
      room + (mode === "checkpoint" ? "" : "&checkpoint=false") + (mode === "log" ? "&packed=false" : ""));
    assert(metrics.offset >= minimum, "Saved log is incomplete or belongs to a different room");
    if (mode !== "checkpoint") assert(!metrics.checkpoint);
    if (mode === "log") assert.equal(metrics.replay.packedFrames, 0);
    const png = createHash("sha256").update(await exportPng({page})).digest("hex");
    if (projects) metrics.project = await projectRoundTrip(browser, url, page, png, mode);
    if (runs.length) {
      assert.equal(metrics.offset, runs[0].offset);
      assert.equal(png, runs[0].png, "checkpoint replay must match full history");
    }
    assert.deepEqual(errors, []);
    await page.close();
    const { rss, peak } = resources();
    runs.push({ mode, png, ...metrics, server: { rssBytes: rss, peakBytes: peak } });
    console.log(JSON.stringify(runs.at(-1)));
    writeFileSync(resolve(out, "replay.json"), JSON.stringify({
      replaySource, room, browser: browser.version(), runs,
    }, null, 2));
  }
}

// Exercise the two failure paths with real room traffic. This runs only on
// disposable browser contexts and a server created by this benchmark.
async function storageRecovery(browser, url) {
  const room = randomUUID();
  const author = await connect(url, room, new Map(), []);
  await waitFor(() => author.ready, "storage author");
  const blocked = await browser.newContext({ viewport: { width: 1280, height: 800 } });
  await blocked.addInitScript(() => {
    const open = IDBFactory.prototype.open;
    IDBFactory.prototype.open = function (name, ...options) {
      if (name.startsWith("drawpile-scratch-")) {
        window.deniedStorage = true;
        throw new DOMException("Test storage denial", "SecurityError");
      }
      return open.call(this, name, ...options);
    };
  });
  const reference = await observe(browser, url, room, false, blocked);
  const live = await observe(browser, url, room);
  const sync = async () => {
    await waitFor(() => author.offset === author.id, "storage sender");
    await Promise.all([reference, live].map(({page}) => page.waitForFunction(offset =>
      window.stats.offset === offset && !document.body.matches("[data-painting],[data-draining],[data-catching-up]"),
      author.id, { timeout: 45000 })));
    const [a, b] = await Promise.all([reference, live].map(exportPng));
    assert(a.equals(b), "history recovery changed the drawing");
    return a;
  };
  author.send(edit([{ AddLayer: 1000 }]));
  for (let tick = 0; tick < 2000; tick++) {
    author.send(stroke(0, tick));
    if (tick % 32 === 31) await waitFor(() => author.offset === author.id, "storage strokes");
  }
  const original = await sync();
  await reference.page.waitForFunction(() => window.deniedStorage);
  assert.equal(await reference.page.evaluate(() => window.benchmarkHistoryOffloaded()), 0);
  await live.page.waitForFunction(() => window.benchmarkHistoryOffloaded() > 0);
  await live.page.evaluate(async () => {
    const [scratch] = (await indexedDB.databases()).filter(d => d.name.startsWith("drawpile-scratch-"));
    const db = await new Promise((resolve, reject) => {
      const open = indexedDB.open(scratch.name);
      open.onsuccess = () => resolve(open.result);
      open.onerror = () => reject(open.error);
    });
    await new Promise((resolve, reject) => {
      const tx = db.transaction("pages", "readwrite");
      tx.oncomplete = resolve;
      tx.onabort = () => reject(tx.error);
      tx.objectStore("pages").clear();
    });
    db.close();
  });
  const reconnect = live.page.waitForEvent("websocket");
  author.send(edit(["Undo"]));
  await reconnect;
  assert(!(await sync()).equals(original), "Undo must affect pixels after cache loss");
  author.send(edit(["Redo"]));
  assert((await sync()).equals(original), "Redo must restore the original drawing");
  assert.deepEqual([...reference.errors, ...live.errors], []);
  author.ws.close();
  await live.page.close();
  await blocked.close();
  console.log("Storage denial, missing IndexedDB pages, reconnect and remote Undo/Redo passed");
}

// Sweep the 2048px canvas at 1:1 after the timed run. Return to center
// after visiting all quadrants, including blocks evicted from the atlas.
async function panProfile(page, clip) {
  const samples = [];
  async function settle() {
    samples.push(await page.evaluate(async () => {
      const frame = () => new Promise(requestAnimationFrame);
      await frame();
      await frame();
      while (document.body.hasAttribute("data-painting")) await frame();
      const gl = window.glProfile();
      return {textureBytes: gl.live, wasmBytes: window.benchmarkMemory.buffer.byteLength};
    }));
  }
  await page.keyboard.press("1");
  await settle();
  const center = PNG.sync.read(await page.screenshot({clip})).data;
  await page.keyboard.down("Space");
  for (const [dx, dy] of [[1,1],[-1,0],[-1,0],[0,-1],[0,-1],[1,0],[1,0],[-1,1]]) {
    await page.mouse.move(440 - dx * 300, 422 - dy * 300);
    await page.mouse.down();
    await page.mouse.move(440 + dx * 300, 422 + dy * 300);
    await page.mouse.up();
    await settle();
  }
  await page.keyboard.up("Space");
  await settle();
  const final = PNG.sync.read(await page.screenshot({clip})).data;
  assert(final.every((value, i) => Math.abs(value - center[i]) <= 8), "pan back must restore every block");
  await page.keyboard.press("Control+0");
  await settle();
  return samples;
}

async function checkLayerScroll(page) {
  const clip = {x: 1065, y: 150, width: 198, height: 520};
  await page.mouse.move(1140, 390);
  const rows = async () => {
    await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
    return page.screenshot({clip});
  };
  const start = await rows();
  await page.mouse.wheel(0, 3000);
  const scrolled = await rows();
  assert(!scrolled.equals(start), "expected the spectator layer list to scroll");
  await page.mouse.wheel(0, -10000);
  const back = await rows();
  assert(back.equals(start), "scrolling back must restore the first layer rows");
  writeFileSync(resolve(out, "layers-top.png"), back);
  writeFileSync(resolve(out, "layers-scrolled.png"), scrolled);
}

async function run(browser, url, count) {
  const name = randomUUID();
  const sent = new Map(), latency = [];
  const editor = await connect(url, name, sent, latency);
  await waitFor(() => editor.ready, "room creator");
  const peers = await Promise.all(Array.from({ length: count }, () => connect(url, name, sent, latency)));
  peers.push(editor);
  await waitFor(() => peers.every(p => p.ready), "initial sync");
  editor.send(edit(setup));
  await waitFor(() => peers.every(p => p.offset === 1), "initial layers");
  // Keep the stack deterministic across runs even when strokes overlap.
  for (let i = 0; i < count; i++) {
    peers[i].send(edit([{ AddLayer: 1000 + i }]));
    await waitFor(() => peers[i].offset === i + 2, "layer " + i);
  }
  await waitFor(() => peers.every(p => p.offset === count + 1), "personal layers");
  // A page from browser.newPage owns its implicit context exclusively.
  // Create an explicit context when exercising a second tab in that profile.
  const profile = diskProfile ? persistent : joinProcess === "tab"
    ? await browser.newContext({ viewport: { width: 1280, height: 800 } }) : null;
  const live = await observe(browser, url, name, false, profile, persistent?.pages()[0]);
  // Include the cost of the empty window in memory samples. Only its
  // creation is outside the timed run. No visit to Drawpile until joinTick.
  const prepared = joinProcess === "prepared"
    ? await browser.newPage({ viewport: { width: 1280, height: 800 } }) : null;
  const memorySession = await live.page.context().newCDPSession(live.page);
  const chromeStart = await chromeMemory.sample();
  const before = resources();
  latency.length = 0;
  const loop = profileAck ? monitorEventLoopDelay({resolution: 10}) : null;
  loop?.enable();
  echoes?.fill(0);
  const schedule = [], delivery = [], windows = [];
  let sampling, sampleError, joining, observerPage, lastAck = 0;
  const sample = async target => {
    const snapshot = await live.page.evaluate(() => {
      const s = window.stats;
      const gaps = s.gaps.slice(s.lastGap ?? 0);
      s.lastGap = s.gaps.length;
      const tasks = s.longTasks.length - (s.lastTask ?? 0);
      s.lastTask = s.longTasks.length;
      return { offset: s.offset, sent: s.sent, gaps, tasks, gl: window.glProfile?.(), wasmBytes: window.benchmarkMemory.buffer.byteLength,
        historyBufferBytes: window.benchmarkHistoryBytes?.(),
        historyAllocatedBytes: window.benchmarkHistoryAllocated?.(),
        historyOffloadedBytes: window.benchmarkHistoryOffloaded?.(),
        historyRestoredBlocks: window.benchmarkHistoryRestored?.(), historyWrites: s.historyWrites,
        painting: document.body.hasAttribute("data-painting") };
    });
    const { gaps, ...metrics } = snapshot;
    if (observerPage) {
      metrics.observer = await observerPage.evaluate(() => ({
        gl: window.glProfile?.(), historyWrites: window.stats.historyWrites,
        historyOffloadedBytes: window.benchmarkHistoryOffloaded?.(),
        historyAllocatedBytes: window.benchmarkHistoryAllocated?.(),
      }));
    }
    metrics.v8 = await heapUsage(memorySession);
    metrics.chrome = await chromeMemory.sample();
    const acknowledged = latency.slice(lastAck);
    lastAck = latency.length;
    const record = { writers: count, pattern, interval, elapsedMs: Math.round(performance.now() - start),
      senderLoopMaxMs: loop ? loop.max / 1e6 : undefined,
      serverMemory: memory.read(),
      ackMs: acknowledged.length ? summary(acknowledged) : null,
      slowAcks: acknowledged.filter(ms => ms >= 100).length,
      target: target + metrics.sent, ...metrics, frames: gaps.length, frameCounts: frameCounts(gaps),
      frameGapMs: gaps.length ? summary(gaps) : null };
    loop?.reset();
    windows.push(record);
    appendFileSync(resolve(out, "windows.jsonl"), JSON.stringify(record) + "\n");
  };
  await live.page.evaluate(({active, raw, rawInterval}) => {
    window.stats.longTasks = [];
    window.stats.recording = true;
    if (!active) return;
    // Exercise the real pointer and optimistic local edit paths,
    // independently of Node writers.
    const canvas = document.querySelector("canvas");
    const costs = [];
    let request, step = 0;
    function dispatch(type) {
      const start = performance.now();
      const up = type === "pointerup";
      canvas.dispatchEvent(new PointerEvent(type, {
        bubbles: true, cancelable: true, pointerId: 77, pointerType: "pen",
        isPrimary: true, button: type === "pointermove" || type === "pointerrawupdate" ? -1 : 0,
        buttons: up ? 0 : 1, pressure: up ? 0 : .7,
        clientX: 370 + (step % 30) * 5, clientY: 360 + 61 * Math.sin(step / 17),
      }));
      costs.push(performance.now() - start);
    }
    function draw() {
      dispatch(step % 30 === 0 ? "pointerdown" : raw ? "pointerrawupdate" : "pointermove");
      if (step % 30 === 29) dispatch("pointerup");
      step++;
      if (!raw) request = requestAnimationFrame(draw);
    }
    request = raw ? setInterval(draw, rawInterval) : requestAnimationFrame(draw);
    window.finishPen = () => {
      if (raw) clearInterval(request);
      else cancelAnimationFrame(request);
      if (step % 30) dispatch("pointerup");
      // Keep the full timing array in Chrome until all ACKs arrive.
      // Serializing a long pen trace here can stall the sender clock.
      window.penCosts = costs;
      return { samples: step, batches: window.stats.sent };
    };
  }, {active: activePen, raw: rawPen, rawInterval});
  const captures = [];
  const captureTicks = new Set(process.env.DRAWPILE_PRESENT === "1" && ticks*interval >= 60000
    ? [.25,.85].map(f=>Math.floor(ticks*f)).filter(t=>Math.abs(t-joinTick)*interval>8000) : []);
  async function capture(seconds) {
    const finish = await startPresentation(live.page);
    await live.page.evaluate(startJoinProbe);
    await sleep(1200);
    const probe = await live.page.evaluate(() => window.stats.probe.finish());
    return {seconds, probe, decode:await finish()};
  }
  const start = performance.now();
  for (let tick = 0; tick < ticks; tick++) {
    const due = start + tick * interval;
    await sleep(Math.max(0, due - performance.now()));
    schedule.push(performance.now() - due);
    if (captureTicks.has(tick)) {
      captures.push(capture(tick*interval/1000).catch(error => { sampleError = error; }));
    }
    if (joinSeconds && tick === joinTick) {
      joining = joinWhileDrawing(joinBrowser ?? browser, url, name, live, latency, start, prepared)
        .then(observer => { observerPage = observer.page; return observer; })
        .catch(error => { sampleError = error; });
    }
    for (let i = 0; i < count; i++) {
      // A writer with a long history undoes the last completed stroke while
      // other clients keep drawing on their own layers, then redoes it.
      const step = tick % 30;
      if (stressUndo && i === 0 && (step === 15 || step === 16)) {
        peers[i].send(edit([step === 15 ? "Undo" : "Redo"]));
      } else peers[i].send(stroke(i, tick));
    }
    if (tick > 0 && tick % 60 === 0) editor.send(edit([{ AddLayer: 7 }]));
    if (edits.has(tick % 60)) editor.send(edit(edits.get(tick % 60)));
    delivery.push(Math.max(...peers.map(p => p.ws.bufferedAmount)));
    if (sampleError) throw sampleError;
    if ((tick + 1) % windowTicks === 0 && !sampling) {
      // Do not stall the sender clock if the main thread is behind.
      sampling = sample(peers.reduce((n, p) => n + p.id, 0))
        .catch(error => { sampleError = error; }).finally(() => { sampling = undefined; });
    }
  }
  const pen = activePen ? await live.page.evaluate(() => window.finishPen()) : null;
  if (pen) assert(pen.batches > 1 && pen.samples > 0, "active browser did not send pen strokes");
  const nodeBatches = peers.reduce((n, p) => n + p.id, 0);
  assert.equal(nodeBatches, count * (ticks + 1) + edits.size * cycles + cycles);
  const expected = nodeBatches + (pen?.batches ?? 0);
  await waitFor(() => peers.every(p => p.offset === expected), "all peers synced");
  const elapsed = performance.now() - start;
  await sampling;
  if (sampleError) throw sampleError;
  assert.equal(sent.size, 0);
  loop?.disable();
  assert.equal(latency.length, nodeBatches - 1 - count);
  assert.equal(new Set(peers.map(p => p.hash.copy().digest("hex"))).size, 1, "different histories");
  const liveStats = await live.page.evaluate(async expected => {
    const start = performance.now();
    while ((window.stats.offset < expected || document.body.matches("[data-painting],[data-draining]"))
      && performance.now() - start < 45000) {
      await new Promise(resolve => setTimeout(resolve, 10));
    }
    await new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    window.stats.recording = false;
    return { ...window.stats, penCosts: window.penCosts, wasmBytes: window.benchmarkMemory.buffer.byteLength,
      historyBufferBytes: window.benchmarkHistoryBytes?.(),
      historyOffloadedBytes: window.benchmarkHistoryOffloaded?.(),
      historyRestoredBlocks: window.benchmarkHistoryRestored?.(),
      historyAllocatedBytes: window.benchmarkHistoryAllocated?.() };
  }, expected);
  assert.equal(liveStats.offset, expected);
  const settledMs = performance.now() - start;
  const after = resources();
  const v8 = await heapUsage(memorySession);
  const chromeEnd = await chromeMemory.sample();
  await memorySession.detach();
  // Keep trace serialization outside the settling and memory measurements.
  // Exclude the extra edits used for cache and Undo verification below.
  if (profileAck) {
    await waitFor(() => commits.at(-1)?.split(" ")[2] >= expected, "server ACK profile");
    if (pen) {
      const replies = await live.page.evaluate(() => window.penEchoes);
      assert.equal(replies.length, pen.batches, "missing browser pen ACK");
      pen.ackMs = summary(replies.map(([, ms]) => ms));
      writeFileSync(resolve(out, "pen-echoes.json"), JSON.stringify(replies));
    }
    writeFileSync(resolve(out, "commits.txt"), commits.join("\n"));
    writeFileSync(resolve(out, "echoes.json"), JSON.stringify(Array.from(echoes.subarray(0, expected))));
  }
  const measuredAcks = {ackMs: summary(latency),
    slowAcks: latency.filter(ms => ms >= 100).length, totalAcks: latency.length};
  const observer = await joining;
  const snapshots = await Promise.all(captures);
  if (sampleError) throw sampleError;
  if (observer?.decode) observer.report.incumbent.presentation = observer.decode();
  if (observer) {
    // Inspect only after the last memory sample. Materializing a cached
    // response during the run can perturb the browser process being measured.
    observer.report.cache = await observer.page.evaluate(async () => {
      const cache = await caches.open("drawpile-checkpoint-v18");
      const entry = await cache.match("/.drawpile/last-checkpoint");
      if (!entry) return null;
      return {codec: entry.headers.get("x-drawpile-codec") ?? "raw", bytes: (await entry.blob()).size};
    });
    assert(observer.report.readyMs < elapsed && observer.report.offset < expected,
      "Observer did not finish joining during drawing. Choose an earlier join time");
    await observer.page.waitForFunction(n => window.stats.offset === n
      && !document.body.matches("[data-painting],[data-draining]"), expected, { timeout: 45000 });
    if (testCacheExpiry) {
      assert(observer.report.cache && joinProcess !== "separate");
      const parentBytes = async () => (await chromeMemory.sample())?.processes
        .find(p => p.type === "browser")?.privateBytes;
      // Shorten only this isolated observer's TTL after the measured run.
      // Leave the clock, database, live document and other tabs untouched.
      const before = await parentBytes();
      await observer.page.evaluate(async () => {
        const cache = await caches.open("drawpile-checkpoint-v18");
        const key = "/.drawpile/last-checkpoint";
        const response = await cache.match(key);
        window.drawpileExpireCheckpoint(cache, key, Number(response.headers.get("x-drawpile-time")), 1);
      });
      await observer.page.waitForFunction(async () => {
        const cache = await caches.open("drawpile-checkpoint-v18");
        return !(await cache.match("/.drawpile/last-checkpoint"));
      }, null, {timeout: 5000});
      await sleep(1000);
      observer.report.cache.expiry = {before, after: await parentBytes()};
    }
    observer.report.finalOffset = expected;
    observer.report.png = createHash("sha256").update(await exportPng(observer)).digest("hex");
    assert.deepEqual(observer.errors, []);
    await observer.page.close();
  }
  const counts = frameCounts(liveStats.gaps);
  writeFileSync(resolve(out, "live-" + count + ".json"), JSON.stringify({
    expected, elapsed, settledMs, windows, frameGapMs: summary(liveStats.gaps), frameCounts: counts,
    wasmBytes: liveStats.wasmBytes, historyBufferBytes: liveStats.historyBufferBytes, v8,
    longTasks: liveStats.longTasks.length, server: after,
  }, null, 2));
  const late = await observe(browser, url, name);
  const joined = resources();
  assert.equal(await late.page.evaluate(() => window.stats.offset), expected);
  const clip = { x: 86, y: 68, width: 708, height: 708 };
  const [a, b] = await Promise.all([live, late].map(p => p.page.screenshot({ clip })));
  assert.deepEqual(live.errors.concat(late.errors), []);
  const first = PNG.sync.read(a).data;
  const second = PNG.sync.read(b).data;
  let maxDiff = 0, totalDiff = 0;
  for (let i = 0; i < first.length; i++) {
    const delta = Math.abs(first[i] - second[i]);
    maxDiff = Math.max(delta, maxDiff);
    totalDiff += delta;
  }
  const meanDiff = totalDiff / first.length;
  if (maxDiff > 8 || meanDiff > .01) {
    writeFileSync(resolve(out, "live.png"), a);
    writeFileSync(resolve(out, "replay.png"), b);
    throw new Error(`live and replay canvases differ: max ${maxDiff}, mean ${meanDiff}`);
  }
  const exports = await Promise.all([live, late].map(exportPng));
  if (!exports[0].equals(exports[1])) {
    writeFileSync(resolve(out, "live-export.png"), exports[0]);
    writeFileSync(resolve(out, "replay-export.png"), exports[1]);
    throw new Error("live and replay PNG exports differ");
  }
  const png = createHash("sha256").update(exports[0]).digest("hex");
  if (observer) assert.equal(observer.report.png, png, "mid-session observer diverged from writers");
  // A fully populated canvas should only upload the blocks in the viewport.
  const zoom = await live.page.evaluate(async () => {
    const frame = () => new Promise(requestAnimationFrame);
    const canvas = document.querySelector("canvas");
    const start = performance.now();
    for (let step = 0; step < 16; step++) {
      canvas.dispatchEvent(new WheelEvent("wheel", {
        clientX: 440, clientY: 422, deltaY: -100, cancelable: true, bubbles: true,
      }));
    }
    await frame();
    await frame();
    while (document.body.hasAttribute("data-painting")) await frame();
    return performance.now() - start;
  });
  const magnified = await live.page.screenshot({ clip });
  assert(!magnified.equals(a), "zoom should change the screen");
  await live.page.keyboard.down("Space");
  await live.page.mouse.move(600, 550);
  await live.page.mouse.down();
  await live.page.mouse.move(250, 180);
  await live.page.mouse.up();
  await live.page.keyboard.up("Space");
  await live.page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
  await live.page.waitForFunction(() => !document.body.hasAttribute("data-painting"));
  assert(!(await live.page.screenshot({clip})).equals(magnified), "pan should reveal new tiles");
  await live.page.keyboard.press("Control+0");
  await live.page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
  await live.page.waitForFunction(() => !document.body.hasAttribute("data-painting"));
  const fitted = PNG.sync.read(await live.page.screenshot({ clip })).data;
  assert(fitted.every((value, i) => Math.abs(value - first[i]) <= 8), "fit after zoom should restore the canvas");
  const pan = glProfile && live.renderer === "webgl2" ? await panProfile(live.page, clip) : undefined;
  if (glProfile && count > 32) await checkLayerScroll(late.page);
  let warm, restoredEditMs;
  if (late.checkpoint) {
    await late.page.waitForFunction(async () => {
      const cache = await caches.open("drawpile-checkpoint-v18");
      return !!(await cache.match("/.drawpile/last-checkpoint"));
    });
    // A cached prefix must still accept new commands sent after the initial join.
    editor.send(edit([{ Raster: [0, { Shape: { shape: "Line", start: [0, 0], end: [512, 512],
      brush: { diameter: 16, color: [2, 24, 51], erase: false } } }] }]));
    await waitFor(() => peers.every(p => p.offset === expected + 1), "post-checkpoint delta");
    assert.equal(new Set(peers.map(p => p.hash.copy().digest("hex"))).size, 1, "different histories after delta");
    await live.page.waitForFunction(n => window.stats.offset === n, expected + 1);
    warm = await join(late.page, late.page.url());
    assert.equal(warm.offset, expected + 1);
    assert(!warm.checkpoint, "cache hit should request only the delta");
    const [updated, resumed] = await Promise.all([live, late].map(exportPng));
    assert(updated.equals(resumed), "cached resume differs from live canvas");
    if (stressUndo) {
      // The last writer's stroke is part of the restored prefix, not the line delta.
      await late.page.evaluate(() => { window.stats.recording = true; });
      restoredEditMs = {};
      for (const [index, action] of ["Undo", "Redo"].entries()) {
        peers[count - 1].send(edit([action]));
        const offset = expected + 2 + index;
        await Promise.all([live, late].map(({page}) =>
          page.waitForFunction(n => window.stats.offset === n && !document.body.hasAttribute("data-draining"), offset)));
        restoredEditMs[action] = await late.page.evaluate(name => window.stats.edits[name].at(-1), action);
        const [current, restored] = await Promise.all([live, late].map(exportPng));
        assert(current.equals(restored), "cached " + action + " differs from live canvas");
        if (action === "Undo") assert(!current.equals(updated), "undo must remove a stroke");
        else assert(current.equals(updated), "redo must restore the stroke");
      }
    }
  }
  let spilledProject;
  if (process.env.DRAWPILE_TEST_SPILL === "1") {
    assert(liveStats.historyOffloadedBytes > 0, "no history evicted during drawing");
    const before = await live.page.evaluate(() => window.benchmarkHistoryRestored());
    const current = await exportPng(live);
    spilledProject = await projectRoundTrip(browser, url, live.page,
      createHash("sha256").update(current).digest("hex"), "indexed-db");
    const restored = await live.page.evaluate(() => window.benchmarkHistoryRestored());
    assert(restored > before, "export should reload evicted project pages");
    assert(before > 0, "Undo should reload evicted layer pages");
  }
  await live.page.close();
  if (!diskProfile) await profile?.close();
  await late.page.close();
  for (const peer of peers) peer.ws.close();
  const result = {
    room: name, writers: count, editors: 1, observers: (activePen ? 0 : 1) + Number(!!observer),
    midJoin: observer?.report, batches: expected,
    presentation: snapshots.map(({seconds,probe,decode}) => ({seconds, probe, ...decode()})),
    browserPen: pen && { ...pen, dispatchMs: summary(liveStats.penCosts) },
    samples: (count * ticks - (stressUndo ? 4 * cycles : 0)) * 6,
    elapsedMs: elapsed, settledMs, pattern, windows, senderDelayMs: summary(schedule),
    replay: { png, maxDiff, meanDiff },
    maxBufferedBytes: Math.max(...delivery), ...measuredAcks,
    server: { cores: (after.cpu - before.cpu) * 1000 / (after.at - before.at), rssBytes: after.rss,
      peakBytes: after.peak, joinedRssBytes: joined.rss, joinedPeakBytes: joined.peak,
      deliveredBytes: peers.reduce((total,p) => total + p.bytes,0) },
    browser: { renderer: live.renderer, v8, lateJoinV8: late.v8, chromeStart, chromeEnd,
      syncMs: summary(liveStats.calls), frameGapMs: summary(liveStats.gaps),
      frameCounts: counts,
      editMs: Object.fromEntries(Object.entries(liveStats.edits).map(([name, times]) =>
        [name, { count: times.length, ...summary(times) }])),
      longTasks: liveStats.longTasks.length, longestTaskMs: Math.max(0, ...liveStats.longTasks),
      wasmBytes: liveStats.wasmBytes, historyBufferBytes: liveStats.historyBufferBytes, lateJoinWasmBytes: late.wasmBytes,
      lateJoinHistoryBufferBytes: late.historyBufferBytes, lateJoinWasmRequests: late.wasmRequests,
      historyAllocatedBytes: liveStats.historyAllocatedBytes, lateJoinHistoryAllocatedBytes: late.historyAllocatedBytes,
      historyOffloadedBytes: liveStats.historyOffloadedBytes,
      historyRestoredBlocks: liveStats.historyRestoredBlocks, historyWrites: liveStats.historyWrites, spilledProject,
      lateJoinMaxGapMs: late.startupMaxGapMs, lateJoinSyncMaxGapMs: late.syncMaxGapMs,
      lateJoinStartup: late.startup,
      lateJoinMs: late.joinMs, lateJoinBytes: late.bytes,
      checkpoint: late.checkpoint, replay: late.replay, warm, restoredEditMs, zoom16Ms: zoom, pan },
  };
  console.log(JSON.stringify({ ...result, windows: windows.length }));
  return result;
}

let browser, joinBrowser, memory, chromeMemory, persistent;
try {
  const [data] = await once(server.stdout, "data", { signal: AbortSignal.timeout(10000) });
  const url = data.toString().trim();
  if (profileAck) {
    createInterface({input: server.stdout}).on("line", line => {
      if (line.startsWith("ack ")) commits.push(line);
    });
  }
  if (!projectSource && !fixture) memory = monitorMemory(server.pid);
  const launch = { channel: "chrome" };
  // An empty path asks Playwright for a fresh temporary on-disk profile.
  // Do not use the user's profile. Incognito can keep IndexedDB in RAM.
  if (diskProfile) {
    persistent = await chromium.launchPersistentContext("", {...launch, viewport: {width: 1280, height: 800}});
    browser = persistent.browser();
  } else browser = await chromium.launch(launch);
  if (!projectSource && !fixture) chromeMemory = await browserMemory(browser);
  // Launch the second process before the sender clock starts. Page startup
  // and loading the Rust UI are still part of the timed join.
  if (joinProcess === "separate") joinBrowser = await chromium.launch(launch);
  const report = { browser: browser.version(), cpu: cpus()[0].model, cores: availableParallelism(),
    interval, ticks, stressUndo, activePen, joinSeconds, joinProcess, graphics, joinGraphics, runs: [] };
  console.log(out);
  if (process.env.DRAWPILE_TEST_STORAGE === "1") {
    assert(!fixture && !projectSource && !joinSeconds);
    await storageRecovery(browser, url);
  } else if (projectSource) {
    const source = resolve("results", projectSource);
    const { runs } = JSON.parse(readFileSync(resolve(source, "replay.json"), "utf8"));
    assert(runs.length && runs.every(run => run.project && ["packed-log", "checkpoint"].includes(run.mode)));
    const results = [];
    for (const { mode, png } of runs) {
      const project = await openProject(browser, url, resolve(source, mode + ".dpr"), png, mode);
      console.log(JSON.stringify({mode, project}));
      results.push({mode, project, png});
      writeFileSync(resolve(out, "projects.json"), JSON.stringify({
        projectSource, browser: browser.version(), runs: results,
      }, null, 2));
    }
  } else if (fixture) {
    await replayRoom(browser, url, fixture);
  } else for (const size of sizes) {
    report.runs.push(await run(browser, url, size));
    writeFileSync(resolve(out, "report.json"), JSON.stringify(report, null, 2));
  }
} finally {
  memory?.close();
  await chromeMemory?.close();
  await joinBrowser?.close();
  if (persistent) await persistent.close();
  else await browser?.close();
  server.kill();
}
