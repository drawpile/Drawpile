// SPDX-License-Identifier: GPL-3.0-or-later
import { chromium } from "playwright-core";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { randomBytes } from "node:crypto";
import { fileURLToPath } from "node:url";
import { PNG } from "pngjs";
import assert from "node:assert/strict";
import { setTimeout as delay } from "node:timers/promises";
import { mkdirSync, mkdtempSync, writeFileSync } from "node:fs";
import { draw } from "./stroke.mjs";
import { checkBatchedStroke, exercisePen } from "./pen.mjs";
import { resolve } from "node:path";

const dir = fileURLToPath(new URL("../../src/web/", import.meta.url));
const binary = process.platform === "win32" ? "server.exe" : "server";
mkdirSync("results", { recursive: true });
const database = resolve(mkdtempSync("results/rooms-"), "test.redb");
let server;
async function startServer() {
  server = spawn(process.env.DRAWPILE_SERVER || "target/native/debug/" + binary, [], {
    cwd: dir, env: { ...process.env, DRAWPILE_ADDR: "127.0.0.1:0", DRAWPILE_DB: database },
    stdio: ["ignore", "pipe", "inherit"],
  });
  const [stdout] = await Promise.race([
    once(server.stdout, "data"),
    once(server, "exit").then(([code]) => { throw new Error("Server exited with code " + code); }),
  ]);
  return stdout.toString().trim();
}
let browser;
const viewport = { width: 1280, height: 800 };
const errors = [];

// Decode the wire format independently of WASM so tests can inspect received commands.
function batch(frame) {
  const view = new DataView(frame.buffer, frame.byteOffset, frame.byteLength);
  const client = Number(view.getBigUint64(0, true));
  const id = Number(view.getBigUint64(8, true));
  const tag = view.getUint8(16);
  if (!tag) return { client, id, commands: JSON.parse(frame.subarray(17).toString()) };
  const commands = [];
  const count = tag & 127;
  if (count) {
    const layer = Number(view.getBigUint64(17, true));
    const brush = {
      diameter: view.getFloat32(25, true), color: [...frame.subarray(29, 32)], erase: !!frame[32],
    };
    for (let i = 0; i < count; i++) {
      const offset = 33 + 12 * i;
      const point = {
        x: view.getFloat32(offset, true), y: view.getFloat32(offset + 4, true),
        pressure: view.getFloat32(offset + 8, true),
      };
      commands.push({ LayerPoint: [layer, brush, point] });
    }
  }
  if (tag & 128) commands.push("End");
  return { client, id, commands };
}

function sync(frame) {
  if (frame[12] === 18 || frame[12] === 2) {
    return { epoch: Number(frame.readBigUInt64LE(0)), offset: frame.readUInt32LE(8), ready: false, batches: [] };
  }
  const batches = [];
  for (let i = 13; i < frame.length;) {
    const len = frame.readUInt16LE(i);
    i += 2;
    batches.push(batch(frame.subarray(i, i + len)));
    i += len;
  }
  return { epoch: Number(frame.readBigUInt64LE(0)), offset: frame.readUInt32LE(8), ready: !!frame[12], batches };
}

async function open(url, create = false, renderer = null) {
  const context = await browser.newContext({ viewport, deviceScaleFactor: 1 });
  const page = await context.newPage();
  await page.addInitScript(() => {
    window.WebSocket = class extends WebSocket {
      constructor(...args) {
        super(...args);
        window.testSocket = this;
      }
    };
  });
  page.setDefaultTimeout(10000);
  page.on("pageerror", error => errors.push(error.message));
  page.on("console", message => {
    if (message.type() === "error") console.error(message.text().slice(0, 180));
  });
  const state = { page, context, received: [], sent: [], sockets: [], tx: 0, rx: 0 };
  page.on("websocket", socket => {
    state.sockets.push(socket);
    socket.on("framereceived", ({ payload }) => {
      if (typeof payload === "string") return;
      state.rx += Buffer.byteLength(payload);
      state.received.push(sync(payload));
    });
    socket.on("framesent", ({ payload }) => {
      if (typeof payload === "string") return;
      state.tx += Buffer.byteLength(payload);
      state.sent.push(batch(payload));
    });
  });
  await page.goto(url);
  if (!create && new URL(url).searchParams.has("room")) {
    assert.equal(state.sockets.length, 0, "opening an invitation must not join the room");
    assert.equal(await page.locator("canvas").count(), 0);
  }
  if (renderer) await page.locator("#renderer").selectOption(renderer);
  await page.locator(create ? "#new-room" : "#startup button").first().click();
  await page.waitForSelector("body[data-ready]");
  if (create) {
    const steps = await page.evaluate(() => performance.getEntriesByType("mark")
      .map(e => e.name).filter(name => name.startsWith("drawpile-pipeline")));
    assert.equal(steps.at(-1), "drawpile-pipelines-ready");
    assert.equal(steps.filter(name => name === "drawpile-pipeline-path_tiles").length, 1);
    assert(!steps.includes("drawpile-pipeline-surfaces"));
  }
  return state;
}

async function waitFor(check, label) {
  for (let i = 0; i < 100; i++) {
    if (await check()) return;
    await delay(50);
  }
  throw new Error("Timed out: " + label);
}

async function line(page, y) {
  await page.mouse.move(250, y);
  await page.mouse.down();
  await page.mouse.move(630, y, { steps: 20 });
  await page.mouse.up();
}

async function pixels(page) {
  const image = PNG.sync.read(await page.screenshot({ clip: { x: 200, y: 100, width: 480, height: 600 } }));
  return image.data;
}

function matches(left, right) {
  // GPU texture atlas placement can slightly change interpolation at tile edges.
  let difference = 0;
  for (let i = 0; i < left.length; i++) {
    const delta = Math.abs(left[i] - right[i]);
    if (delta > 8) return false;
    difference += delta;
  }
  return difference / left.length < 0.01;
}

async function sameCanvas(a, b, label) {
  try {
    await waitFor(async () => matches(await pixels(a.page), await pixels(b.page)), label);
  } catch (error) {
    for (const [i, client] of [a, b].entries()) {
      await client.page.screenshot({ path: "results/room-failure-" + i + ".png" });
      console.log(i, client.sent.length, client.received.at(-1)?.offset);
    }
    throw error;
  }
}

async function realtime(sender, observer) {
  const input = await sender.context.newCDPSession(sender.page);
  const output = await observer.context.newCDPSession(observer.page);
  await observer.page.evaluate(() => {
    window.arrivals = [];
    let idle = true;
    window.testSocket.addEventListener("message", event => {
      const time = performance.timeOrigin + event.timeStamp;
      const frame = new DataView(event.data);
      for (let offset = 13; offset < frame.byteLength;) {
        const tag = frame.getUint8(offset + 2 + 16);
        if (idle && (tag & 127)) window.arrivals.push(time);
        idle = !!(tag & 128);
        offset += 2 + frame.getUint16(offset, true);
      }
    });
  });
  const before = await observer.page.screenshot();
  const initialRx = observer.rx;
  const samples = await draw(sender.page, input, before, output);
  await waitFor(() => observer.received.at(-1).batches.at(-1)?.commands.at(-1) === "End", "last stroke");
  await sameCanvas(sender, observer, "remote stroke pixels");
  const arrivals = await observer.page.evaluate(() => window.arrivals);
  assert.equal(arrivals.length, samples.length);
  const summarize = values => {
    const sorted = values.toSorted((a, b) => a - b);
    const mid = sorted.length / 2;
    return { median: (sorted[mid-1] + sorted[mid]) / 2, p95: sorted[Math.ceil(sorted.length * .95) - 1] };
  };
  const report = {
    samples: samples.length,
    inputEvents: samples.reduce((n, s) => n + s.inputEvents, 0),
    frames: sender.sent.length, txBytes: sender.tx, rxBytes: observer.rx - initialRx,
    arrivalMs: summarize(samples.map((s,i) => arrivals[i] - s.inputTime)),
    visibleMs: summarize(samples.map(s => s.latencyMs)),
  };
  console.log(report);
  writeFileSync(resolve(database, "../realtime.json"), JSON.stringify({ report, samples, arrivals }, null, 2));
}

const ready = client => client.received.at(-1)?.ready;
async function assertRejected(room, commands, claimedClient) {
  const url = new URL(room);
  const socket = new WebSocket(url.origin.replace("http", "ws") + "/ws/" +
    url.searchParams.get("room") + "?epoch=0&offset=0", { headers: { Origin: url.origin } });
  const signal = AbortSignal.timeout(5000);
  await once(socket, "open", { signal });
  const identity = once(socket, "message", { signal });
  socket.send(randomBytes(32).toString("hex"));
  const [{ data }] = await identity;
  const id = BigInt(data.split(":")[0]);
  const message = Buffer.alloc(17);
  message.writeBigUInt64LE(claimedClient ?? id, 0);
  message.writeBigUInt64LE(1n, 8);
  const closed = once(socket, "close", { signal });
  socket.send(Buffer.concat([message, Buffer.from(JSON.stringify(commands))]));
  assert.equal((await closed)[0].code, 1008);
}

async function sharedLink(first) {
  const invite = first.page.waitForEvent("dialog").then(async dialog => {
    const link = dialog.defaultValue();
    await dialog.dismiss();
    return link;
  });
  await first.page.mouse.click(1246, 22);
  return invite;
}

async function exerciseRenderer(url, room, first, second) {
  assert.equal(new URL(first.page.url()).searchParams.get("renderer"), "webgl2");
  assert.equal(await first.page.evaluate(() => !!document.querySelector("canvas").getContext("webgl2")), true);
  assert.equal(await sharedLink(first), room);
  const blank = await pixels(second.page);
  await line(first.page, 180);
  await waitFor(() => second.received.some(msg => msg.batches.length), "WebGL2 broadcast");
  await sameCanvas(first, second, "mixed renderer stroke");
  assert(!blank.equals(await pixels(second.page)));
  await first.page.keyboard.press("Control+z");
  await waitFor(async () => matches(blank, await pixels(second.page)), "undo WebGL2 stroke");
  await line(second.page, 300);
  await waitFor(async () => !matches(blank, await pixels(first.page)), "remote stroke on WebGL2");
  await sameCanvas(first, second, "mixed renderer reverse sync");

  // Simulate an unavailable WebGL2 device before GPUI creates a surface.
  const unavailable = await browser.newPage({ viewport });
  unavailable.on("pageerror", error => errors.push(error.message));
  await unavailable.addInitScript(() => {
    const getContext = HTMLCanvasElement.prototype.getContext;
    HTMLCanvasElement.prototype.getContext = function (type, ...args) {
      return type === "webgl2" ? null : getContext.call(this, type, ...args);
    };
  });
  await unavailable.goto(first.page.url());
  await unavailable.waitForFunction(() => performance.getEntriesByType("resource")
    .some(e => e.name.endsWith("/drawpile_bg.wasm")));
  assert.equal(await unavailable.locator("canvas").count(), 0);
  assert.equal(await unavailable.locator("#renderer").inputValue(), "webgl2");
  await unavailable.locator("#startup button").click();
  const retry = unavailable.locator("#graphics-error a");
  await retry.waitFor({ state: "visible", timeout: 8000 });
  const automatic = new URL(room);
  automatic.searchParams.set("renderer", "auto");
  assert.equal(await retry.getAttribute("href"), automatic.href);
  await retry.click();
  await unavailable.waitForURL(automatic.href);
  assert.equal(await unavailable.locator("#renderer").inputValue(), "auto");
  await unavailable.close();
  const metered = await browser.newPage({ viewport });
  await metered.addInitScript(() => {
    Object.defineProperty(navigator, "connection", { value: {saveData: true} });
  });
  const requests = [];
  metered.on("request", req => requests.push(new URL(req.url()).pathname));
  await metered.goto(room);
  assert(!requests.includes("/drawpile_bg.wasm"), "respect data saver before Join");
  await metered.locator("#startup button").click();
  await metered.waitForSelector("body[data-ready]:not([data-catching-up])");
  assert.equal(requests.filter(path => path === "/drawpile_bg.wasm").length, 1);
  await metered.close();
  console.log("WebGL2 selection, renderer-independent invite, mixed drawing, undo and retry passed");
}

async function exerciseRooms(url, room, first, second) {
  assert.equal(await sharedLink(first), room);
  const before = await pixels(first.page);
  await line(first.page, 180);
  await waitFor(() => second.received.some(msg => msg.batches.some(b => b.commands.includes("End")))
    && first.sent.at(-1)?.commands.at(-1) === "End", "mouse stroke broadcast");
  await sameCanvas(first, second, "first stroke");
  assert(!before.equals(await pixels(second.page)));
  console.log("Cross-client mouse stroke, batches:", first.sent.length);
  await checkBatchedStroke(first, second, waitFor);
  await sameCanvas(first, second, "batched stroke");
  await Promise.all([line(first.page, 270), line(second.page, 320)]);
  await waitFor(() => second.sent.length && first.received.some(msg => msg.batches.some(batch =>
    batch.client === second.sent[0].client)), "concurrent drawing");
  await sameCanvas(first, second, "concurrent strokes");
  const firstInk = first.sent.flatMap(batch => batch.commands).find(cmd => cmd.LayerPoint);
  const secondInk = second.sent.flatMap(batch => batch.commands).find(cmd => cmd.LayerPoint);
  assert.equal(firstInk.LayerPoint[0], 0);
  assert.notEqual(secondInk.LayerPoint[0], 0);
  assert(second.sent.some(batch => batch.commands.some(cmd => cmd.AddLayer === secondInk.LayerPoint[0])));
  await assertRejected(room, [{ AddLayer: 99 }, { Rename: [0, "Other"] }]);
  await assertRejected(room, ["Clear"]);
  await assertRejected(room, [{ AddLayer: 99 }], 1n);
  const sockets = second.sockets.length;
  const sent = second.sent.length;
  const received = second.received.length;
  await second.page.reload();
  // Issue the first pen contact as soon as Rust applies the live edge,
  // before GPUI can render another frame and repair the active layer.
  await second.page.evaluate(() => {
    const observer = new MutationObserver(records => {
      if (!records.some(record => record.oldValue !== null)
        || document.body.hasAttribute("data-catching-up")) return;
      observer.disconnect();
      const canvas = document.querySelector("canvas");
      for (const type of ["pointerdown", "pointerup"]) {
        canvas.dispatchEvent(new PointerEvent(type, {
          pointerId: 85, pointerType: "pen", isPrimary: true, bubbles: true,
          button: 0, buttons: type === "pointerdown" ? 1 : 0, pressure: .6,
          clientX: 240, clientY: 345,
        }));
      }
    });
    observer.observe(document.body, {attributeOldValue: true, attributeFilter: ["data-catching-up"]});
  });
  await second.page.locator("#startup button").first().click();
  await waitFor(() => second.sockets.length > sockets && second.received.slice(received).some(msg => msg.ready)
    && second.sent.slice(sent).some(b => b.commands.includes("End")), "first edit after same-tab rejoin");
  const resumed = second.sent.slice(sent).flatMap(batch => batch.commands).find(cmd => cmd.LayerPoint);
  assert.equal(second.sent[sent].client, second.sent[0].client);
  assert.equal(resumed.LayerPoint[0], secondInk.LayerPoint[0]);
  assert(!second.sent.slice(sent).some(b => b.commands.some(cmd => cmd.AddLayer !== undefined)));
  await line(second.page, 345);
  await sameCanvas(first, second, "same-tab edits");
  const layerRows = () => first.page.screenshot({ clip: { x: 1058, y: 228, width: 215, height: 119 } });
  const allRows = await layerRows();
  const outgoing = first.sent.length;
  await first.page.mouse.click(1174, 67);
  await waitFor(async () => !matches(allRows, await layerRows()), "show only owned layers");
  await first.page.screenshot({ path: "results/my-layers.png" });
  await sameCanvas(first, second, "filter must leave the canvas unchanged");
  await first.page.mouse.click(1174, 67);
  await waitFor(async () => matches(allRows, await layerRows()), "restore layer list");
  assert.equal(first.sent.length, outgoing, "filter must stay local");
  console.log("Separate drawing layers passed");

  const previous = first.received.at(-1);
  const cursor = previous.offset + previous.batches.length;
  await first.context.setOffline(true);
  await first.page.evaluate(() => window.testSocket.close());
  await waitFor(() => first.sockets[0].isClosed(), "disconnect");
  await line(first.page, 420);
  await line(second.page, 480);
  assert(!(await pixels(first.page)).equals(await pixels(second.page)));
  await first.context.setOffline(false);
  await waitFor(() => first.sockets.length > 1 && first.received.some(msg => msg.offset === cursor && msg.batches.length), "resume");
  await sameCanvas(first, second, "replayed offline stroke");
  const late = await open(room);
  await waitFor(() => ready(late), "late join");
  await sameCanvas(first, late, "late join history");
  console.log("Reconnect, replay, and late join passed");
  const prior = await pixels(first.page);
  await first.page.mouse.click(1250, 68);
  await waitFor(() => second.received.some(msg => msg.batches.some(batch =>
    batch.commands.some(cmd => cmd.AddLayer))), "new layer");
  await first.page.mouse.click(917, 295);
  await line(first.page, 550);
  await sameCanvas(first, second, "red stroke on new layer");
  assert(!prior.equals(await pixels(first.page)));
  await first.page.mouse.click(145, 22);
  await sameCanvas(first, second, "undo");
  await waitFor(async () => matches(prior, await pixels(first.page)), "undo preserves existing strokes");
  await first.page.mouse.click(200, 22);
  await waitFor(async () => !matches(prior, await pixels(first.page)), "redo");
  await sameCanvas(first, second, "redo sync");
  await first.page.keyboard.press("Control+z");
  await waitFor(async () => matches(prior, await pixels(first.page)), "keyboard undo");
  await first.page.keyboard.press("Control+Shift+z");
  await waitFor(async () => !matches(prior, await pixels(first.page)), "keyboard redo");
  await sameCanvas(first, second, "shortcut sync");
  const download = first.page.waitForEvent("download");
  await first.page.mouse.click(83, 22);
  const file = await download;
  const chunks = [];
  for await (const chunk of await file.createReadStream()) chunks.push(chunk);
  const image = PNG.sync.read(Buffer.concat(chunks));
  assert.deepEqual([image.width, image.height], [2048, 2048]);
  const red = ((Math.floor((550 - 68) * 2048 / 708) * 2048) + 1024) * 4;
  assert(image.data[red] > image.data[red + 1] + 60, "expected red stroke in exported PNG");
  await first.page.mouse.click(1080, 255);
  await waitFor(async () => matches(prior, await pixels(first.page)), "hide top layer");
  await sameCanvas(first, second, "layer visibility sync");
  console.log("Layers, undo, redo, color and PNG passed");
  const other = await open(url, true);
  await waitFor(() => ready(other), "second room");
  assert(before.equals(await pixels(other.page)));
  const expected = await pixels(first.page);
  const epoch = first.received.at(-1).epoch;
  for (const client of [first, second, late, other]) await client.context.close();
  const stopped = once(server, "exit");
  server.kill();
  await stopped;
  const restart = await startServer();
  const restored = await open(restart + "/" + new URL(room).search);
  await waitFor(() => ready(restored), "reopened room");
  assert.equal(restored.received.at(-1).epoch, epoch);
  await waitFor(async () => matches(expected, await pixels(restored.page)), "durable canvas");
  console.log("Persisted room restored after server restart");
  const local = await open(restart);
  const page = local.page;
  await page.keyboard.press("f");
  await page.mouse.move(1033, 150);
  await page.mouse.down();
  await page.mouse.move(942, 241, { steps: 6 });
  await page.mouse.up();
  await page.mouse.move(924, 190);
  await page.mouse.down();
  await page.mouse.move(1001, 90, { steps: 6 });
  await page.mouse.up();
  await page.screenshot({ path: "results/picker.png" });
  await page.mouse.click(440, 400);
  await waitFor(async () => (await pixels(page)).subarray(0, 3).join() === "0,255,255", "HSV picker fill");
  await page.keyboard.press("Control+z");
  await waitFor(async () => (await pixels(page))[0] === 255, "undo picker fill");
  console.log("HSV picker drag and fill passed");
  await page.mouse.click(1006, 295);
  await page.keyboard.press("f");
  await page.mouse.click(440, 400);
  await waitFor(async () => (await pixels(page))[1] === 112, "fill");
  await page.mouse.click(917, 295);
  await page.keyboard.press("i");
  await page.mouse.click(440, 400);
  await page.mouse.click(1250, 68);
  await line(page, 180);
  await page.mouse.click(917, 295);
  await line(page, 180);
  const projectDownload = page.waitForEvent("download");
  await page.mouse.click(84, 22);
  const project = await projectDownload;
  const projectChunks = [];
  for await (const chunk of await project.createReadStream()) projectChunks.push(chunk);
  const contents = Buffer.concat(projectChunks);
  const [, commands] = JSON.parse(contents.toString());
  assert(commands.some(([, cmd]) => cmd.LayerPoint?.[1].color.join() === "40,112,223"), "eyedropper");
  const saved = await pixels(page);
  const reopened = await open(restart);
  await reopened.page.locator("#project-file").setInputFiles({
    name: "drawing.dpr", mimeType: "application/json", buffer: contents,
  });
  await waitFor(async () => matches(saved, await pixels(reopened.page)), "project open");
  await reopened.page.keyboard.press("Control+z");
  await waitFor(async () => !matches(saved, await pixels(reopened.page)), "undo after open");
  const imported = await open(restart);
  const sample = new PNG({ width: 256, height: 256 });
  sample.data.fill(Buffer.from([255, 0, 0, 128]));
  await imported.page.locator("#project-file").setInputFiles({
    name: "source.png", mimeType: "image/png", buffer: PNG.sync.write(sample),
  });
  const center = (322 * 480 + 240) * 4;
  await waitFor(async () => (await pixels(imported.page)).subarray(center, center + 3).join() === "255,127,127", "PNG alpha");
  const original = await pixels(imported.page);
  await imported.page.mouse.click(440, 422);
  await waitFor(async () => !matches(original, await pixels(imported.page)), "draw over PNG");
  const painted = await pixels(imported.page);
  const saveImage = imported.page.waitForEvent("download");
  await imported.page.mouse.click(84, 22);
  const payload = [];
  for await (const chunk of await (await saveImage).createReadStream()) payload.push(chunk);
  const imageProject = Buffer.concat(payload);
  assert.equal(imageProject.subarray(0, 4).toString(), "DPR2");
  await imported.context.close();
  const loadedImage = await open(restart);
  await loadedImage.page.locator("#project-file").setInputFiles({
    name: "image.dpr", mimeType: "application/octet-stream", buffer: imageProject,
  });
  await waitFor(async () => matches(painted, await pixels(loadedImage.page)), "PNG project open");
  await loadedImage.page.keyboard.press("Control+z");
  await waitFor(async () => matches(original, await pixels(loadedImage.page)), "undo over PNG");
  await loadedImage.context.close();
  console.log("PNG alpha, local project and undo passed");
  for (const [extension, mime] of [["jpg", "image/jpeg"], ["webp", "image/webp"]]) {
    const picture = await open(restart);
    const buffer = await picture.page.evaluate(async type => {
      const canvas = document.createElement("canvas");
      canvas.width = canvas.height = 256;
      const brush = canvas.getContext("2d");
      brush.fillStyle = type === "image/jpeg" ? "rgb(16,128,240)" : "rgba(16,128,240,.5)";
      brush.fillRect(0, 0, 256, 256);
      const blob = await new Promise(resolve => canvas.toBlob(resolve, type, 1));
      if (blob.type !== type) throw new Error("Failed to create " + type);
      return Array.from(new Uint8Array(await blob.arrayBuffer()));
    }, mime);
    const expected = extension === "jpg" ? [16,128,240] : [135,191,247];
    await picture.page.locator("#project-file").setInputFiles({
      name: "source." + extension, mimeType: mime, buffer: Buffer.from(buffer),
    });
    await waitFor(async () => {
      const rgb = (await pixels(picture.page)).subarray(center, center + 3);
      return expected.every((value, index) => Math.abs(value - rgb[index]) <= 4);
    }, "open " + mime);
    const base = await pixels(picture.page);
    await line(picture.page, 192);
    await waitFor(async () => !matches(base, await pixels(picture.page)), "edit over " + mime);
    await picture.page.keyboard.press("Control+z");
    await waitFor(async () => matches(base, await pixels(picture.page)), "undo over " + mime);
    await picture.page.keyboard.press("p");
    await picture.page.keyboard.press(extension === "jpg" ? "2" : "3");
    if (extension === "jpg") {
      await picture.page.keyboard.press("ArrowRight");
      await picture.page.screenshot({ path: "results/export-dialog.png" });
    }
    const exported = picture.page.waitForEvent("download");
    await picture.page.keyboard.press("Enter");
    const file = await exported;
    assert.equal(file.suggestedFilename(), "drawpile." + extension);
    const encoded = [];
    for await (const part of await file.createReadStream()) encoded.push(part);
    const bytes = Buffer.concat(encoded);
    if (extension === "jpg") assert(bytes.subarray(0, 3).equals(Buffer.from([255, 216, 255])));
    else assert.equal(bytes.subarray(8,12).toString(), "WEBP");
    // Decode with Chrome, independently of the Rust encoder.
    const info = await picture.page.evaluate(async ({data, type}) => {
      const image = await createImageBitmap(new Blob([Uint8Array.from(atob(data), c => c.charCodeAt(0))], {type}));
      const ctx = document.createElement("canvas").getContext("2d");
      ctx.drawImage(image, 1024, 1024, 1, 1, 0, 0, 1, 1);
      const rgb = Array.from(ctx.getImageData(0, 0, 1, 1).data);
      const size = [image.width, image.height];
      image.close();
      return {rgb, size};
    }, {data: bytes.toString("base64"), type: mime});
    assert.deepEqual(info.size, [2048, 2048]);
    assert(expected.every((value, index) => Math.abs(value - info.rgb[index]) <= 5), "export colors " + mime);
    assert.equal(info.rgb[3], 255);
    await waitFor(async () => matches(base, await pixels(picture.page)), "unchanged after " + mime);
    await picture.context.close();
  }
  console.log("Still JPEG and WebP import, drawing, undo and flattened export passed");
  await page.mouse.move(440, 400);
  await page.mouse.wheel(0, -100);
  await waitFor(async () => !matches(saved, await pixels(page)), "zoom");
  await page.keyboard.down("Space");
  await page.mouse.down();
  await page.mouse.move(500, 430);
  await page.mouse.up();
  await page.keyboard.up("Space");
  await page.keyboard.press("Control+0");
  await waitFor(async () => matches(saved, await pixels(page)), "fit");
  await page.keyboard.press("Control+=");
  await waitFor(async () => !matches(saved, await pixels(page)), "keyboard zoom in");
  await page.keyboard.press("Control+-");
  await waitFor(async () => matches(saved, await pixels(page)), "keyboard zoom out");
  await page.keyboard.press("1");
  await waitFor(async () => !matches(saved, await pixels(page)), "actual size");
  await page.keyboard.press("Control+0");
  await waitFor(async () => matches(saved, await pixels(page)), "fit after actual size");
  await page.keyboard.press("s");
  await page.mouse.move(230, 160);
  await page.mouse.down();
  await page.mouse.move(650, 202);
  await page.mouse.up();
  await page.keyboard.press("Control+x");
  await waitFor(async () => !matches(saved, await pixels(page)), "cut selection");
  await page.keyboard.press("Control+v");
  await page.keyboard.press("Escape");
  await waitFor(async () => matches(saved, await pixels(page)), "paste selection");
  await page.keyboard.press("s");
  await page.mouse.move(230, 160);
  await page.mouse.down();
  await page.mouse.move(650, 202);
  await page.mouse.up();
  await page.mouse.move(440, 180);
  await page.mouse.down();
  await page.mouse.move(440, 290);
  await page.mouse.up();
  await page.keyboard.press("Escape");
  await waitFor(async () => !matches(saved, await pixels(page)), "move selection");
  await page.keyboard.press("Control+z");
  await waitFor(async () => matches(saved, await pixels(page)), "undo transform");
  console.log("Fill, eyedropper, local project, zoom, pan, cut, paste and move passed");
  const shapeClient = await open(restart, true);
  const shapeObserver = await open(shapeClient.page.url());
  await waitFor(() => ready(shapeClient) && ready(shapeObserver), "shape room");
  const shapePage = shapeClient.page;
  for (const [key, shape, y] of [["u", "Line", 160], ["r", "Rectangle", 235], ["o", "Ellipse", 420]]) {
    await shapePage.mouse.click(24, {u: 310, r: 350, o: 390}[key]);
    await shapePage.mouse.move(250, y);
    await shapePage.mouse.down();
    await shapePage.mouse.move(595, y + 110);
    await shapePage.mouse.up();
    await waitFor(() => shapeObserver.received.some(msg => msg.batches.some(batch =>
      batch.commands.some(cmd => cmd.Raster?.[1]?.Shape?.shape === shape))), shape);
    await sameCanvas(shapeClient, shapeObserver, shape);
  }
  await shapePage.screenshot({ path: "results/shapes.png" });
  const hasCommand = predicate => shapeObserver.received.some(msg =>
    msg.batches.some(batch => batch.commands.some(predicate)));
  // Pick the 8px preset, then check single-pixel changes over the wire.
  await shapePage.mouse.click(959, 420);
  await shapePage.keyboard.press("]");
  for (const [key, shape, y] of [["r", "Rectangle", 310], ["o", "Ellipse", 510], ["u", "Line", 650]]) {
    await shapePage.keyboard.press(key);
    await shapePage.keyboard.down("Shift");
    await shapePage.mouse.move(425, y);
    await shapePage.mouse.down();
    await shapePage.mouse.move(524, y + 22);
    await shapePage.mouse.up();
    await shapePage.keyboard.up("Shift");
    await waitFor(() => hasCommand(cmd => {
      const op = cmd.Raster?.[1]?.Shape;
      if (op?.shape !== shape || op.brush.diameter !== 9) return false;
      const dx = Math.abs(op.end[0] - op.start[0]);
      const dy = Math.abs(op.end[1] - op.start[1]);
      return dx > 0 && (key === "u" ? dy === 0 : dx === dy);
    }), "constrained " + shape);
    await sameCanvas(shapeClient, shapeObserver, "constrained " + shape);
  }
  await shapePage.screenshot({ path: "results/constrained.png" });
  const beforeFlip = await pixels(shapeObserver.page);
  await shapePage.keyboard.press("Control+a");
  await shapePage.keyboard.press("Control+c");
  await waitFor(() => hasCommand(cmd => cmd.Copy?.[1]?.w === 2048 && cmd.Copy[1].h === 2048), "select all");
  const afterCopy = shapeClient.sent.length;
  await shapePage.keyboard.press("ArrowRight");
  await shapePage.keyboard.press("Control+d");
  await shapePage.keyboard.press("Delete");
  await shapePage.mouse.move(231, 119);
  await shapePage.mouse.down();
  await shapePage.mouse.move(580, 271);
  await shapePage.mouse.up();
  assert.equal(shapeClient.sent.length, afterCopy, "clamped nudge and deselect must be local");
  for (const [key, dx, dy] of [["Shift+ArrowRight", 10, 0], ["ArrowDown", 0, 1]]) {
    await shapePage.keyboard.press(key);
    await waitFor(() => hasCommand(cmd => {
      const op = cmd.Raster?.[1]?.Transform;
      return op && !op.copy && op.to.x - op.from.x === dx && op.to.y - op.from.y === dy;
    }), "nudge " + key);
  }
  await shapePage.keyboard.press("Escape");
  await waitFor(async () => !matches(beforeFlip, await pixels(shapeObserver.page)), "nudge pixels");
  await sameCanvas(shapeClient, shapeObserver, "nudge");
  await shapePage.keyboard.press("Control+z");
  await shapePage.keyboard.press("Control+z");
  await waitFor(async () => matches(beforeFlip, await pixels(shapeObserver.page)), "undo nudge");
  await sameCanvas(shapeClient, shapeObserver, "undo nudge");
  console.log("Full selection, deselection, constrained keyboard moves and remote undo passed");
  for (const key of ["h", "v"]) {
    await shapePage.keyboard.press("s");
    await shapePage.mouse.move(231, 119);
    await shapePage.mouse.down();
    await shapePage.mouse.move(580, 271);
    await shapePage.mouse.up();
    await shapePage.keyboard.press(key);
    await shapePage.keyboard.press("Escape");
    await waitFor(() => hasCommand(cmd => cmd.Raster?.[1]?.Flip?.vertical === (key === "v")), "flip " + key);
    await waitFor(async () => !matches(beforeFlip, await pixels(shapeObserver.page)), "flip pixels " + key);
    await sameCanvas(shapeClient, shapeObserver, "flip " + key);
    await shapePage.keyboard.press("Control+z");
    await waitFor(async () => matches(beforeFlip, await pixels(shapeObserver.page)), "undo flip " + key);
    await sameCanvas(shapeClient, shapeObserver, "undo flip " + key);
  }
  console.log("Horizontal and vertical selection flips and remote undo passed");
  // Similar colors must fill disconnected regions inside the selection.
  // The receiver only sees the bounded edit, including its tolerance.
  await shapePage.keyboard.press("s");
  await shapePage.mouse.move(231, 119);
  await shapePage.mouse.down();
  await shapePage.mouse.move(580, 271);
  await shapePage.mouse.up();
  await shapePage.keyboard.press("Shift+f");
  await shapePage.keyboard.press("]");
  await shapePage.screenshot({ path: "results/bucket.png" });
  const beforeBucket = shapeClient.sent.length;
  await shapePage.mouse.click(350, 410);
  assert.equal(shapeClient.sent.length, beforeBucket, "no fill outside selection");
  await shapePage.mouse.click(255, 137);
  await shapePage.keyboard.press("Control+d");
  await waitFor(() => hasCommand(cmd => {
    const op = cmd.Raster?.[1]?.Bucket;
    return op?.area === "Similar" && op.tolerance === 1 && op.opacity === 100 && !op.preserve_alpha
      && op.rect.w < 2048 && op.rect.h < 2048;
  }), "clipped similar fill");
  await waitFor(async () => !matches(beforeFlip, await pixels(shapeObserver.page)), "fill received");
  await sameCanvas(shapeClient, shapeObserver, "clipped similar fill");
  const filled = await pixels(shapeObserver.page);
  assert(matches(filled.subarray(480 * 4 * 210), beforeFlip.subarray(480 * 4 * 210)), "fill left lower half alone");
  await shapePage.keyboard.press("Control+z");
  await waitFor(async () => matches(beforeFlip, await pixels(shapeObserver.page)), "undo fill");
  await shapePage.keyboard.press("Control+y");
  await waitFor(async () => matches(filled, await pixels(shapeObserver.page)), "redo fill");
  await shapePage.keyboard.press("Control+z");
  await waitFor(async () => matches(beforeFlip, await pixels(shapeObserver.page)), "undo fill again");
  await shapePage.keyboard.press("s");
  await shapePage.mouse.move(231, 119);
  await shapePage.mouse.down();
  await shapePage.mouse.move(580, 271);
  await shapePage.mouse.up();
  await shapePage.keyboard.press("f");
  await shapePage.mouse.click(917, 295); // red swatch
  await shapePage.mouse.click(853, 490); // opacity -5
  await shapePage.mouse.click(881, 526); // preserve alpha
  await shapePage.mouse.click(898, 560); // fill selection
  await shapePage.keyboard.press("Control+d");
  await waitFor(() => hasCommand(cmd => {
    const op = cmd.Raster?.[1]?.Bucket;
    return op?.area === "Selection" && op.preserve_alpha && op.opacity === 95;
  }), "selection fill controls");
  await waitFor(async () => !matches(beforeFlip, await pixels(shapeObserver.page)), "recolored lines");
  await sameCanvas(shapeClient, shapeObserver, "preserve alpha");
  const tinted = await pixels(shapeObserver.page);
  assert(matches(tinted.subarray(0, 4 * 480 * 45), beforeFlip.subarray(0, 4 * 480 * 45)), "blank pixels unchanged");
  await shapePage.keyboard.press("Control+z");
  await waitFor(async () => matches(beforeFlip, await pixels(shapeObserver.page)), "undo selection fill");
  await shapePage.mouse.click(887, 295);
  console.log("Bounded similar fill, tolerance, remote undo and redo passed");
  // A gradient is a single, bounded layer edit. The selection is local to
  // the sender and is included in the operation, not sent as pointer events.
  await shapePage.keyboard.press("s");
  await shapePage.mouse.move(231, 119);
  await shapePage.mouse.down();
  await shapePage.mouse.move(580, 271);
  await shapePage.mouse.up();
  await shapePage.keyboard.press("g");
  const beforeDrag = shapeClient.sent.length;
  await shapePage.mouse.click(300, 160);
  await shapePage.keyboard.down("Shift");
  await shapePage.mouse.move(240, 185);
  await shapePage.mouse.down();
  await shapePage.mouse.move(565, 202);
  await shapePage.screenshot({ path: "results/gradient-drag.png" });
  assert.equal(shapeClient.sent.length, beforeDrag, "zero-length and preview must stay local");
  await shapePage.mouse.up();
  await shapePage.keyboard.up("Shift");
  await shapePage.keyboard.press("Control+d");
  await waitFor(() => hasCommand(cmd => {
    const op = cmd.Raster?.[1]?.Gradient;
    return op && !op.gradient.radial && op.gradient.start[1] === op.gradient.end[1]
      && op.rect.w < 2048 && op.rect.h < 2048;
  }), "linear gradient clipped to selection");
  await waitFor(async () => !matches(beforeFlip, await pixels(shapeObserver.page)), "gradient received");
  await sameCanvas(shapeClient, shapeObserver, "linear gradient");
  const clipped = await pixels(shapeObserver.page);
  assert(matches(clipped.subarray(480 * 4 * 210), beforeFlip.subarray(480 * 4 * 210)), "gradient left lower half alone");
  await shapePage.keyboard.press("Control+z");
  await waitFor(async () => matches(beforeFlip, await pixels(shapeObserver.page)), "undo gradient");
  await shapePage.keyboard.press("Control+y");
  await waitFor(async () => matches(clipped, await pixels(shapeObserver.page)), "redo gradient");
  await shapePage.keyboard.press("Control+z");
  await waitFor(async () => matches(beforeFlip, await pixels(shapeObserver.page)), "undo gradient again");
  await shapePage.keyboard.press("Shift+g");
  await shapePage.keyboard.press("x");
  await shapePage.mouse.move(426, 350);
  await shapePage.mouse.down();
  await shapePage.mouse.move(688, 542);
  await shapePage.mouse.up();
  await waitFor(() => hasCommand(cmd => {
    const op = cmd.Raster?.[1]?.Gradient;
    return op?.gradient.radial && op.rect.w === 2048 && op.rect.h === 2048
      && op.gradient.colors[0].every(c => c === 255);
  }), "radial gradient with reversed stops");
  await waitFor(async () => !matches(beforeFlip, await pixels(shapeObserver.page)), "radial gradient pixels");
  await sameCanvas(shapeClient, shapeObserver, "radial gradient");
  await shapePage.screenshot({ path: "results/gradient.png" });
  await shapePage.keyboard.press("Control+z");
  await shapePage.keyboard.press("Escape");
  await waitFor(async () => matches(beforeFlip, await pixels(shapeObserver.page)), "undo radial gradient");
  await sameCanvas(shapeClient, shapeObserver, "undo radial gradient");
  console.log("Clipped linear and full radial gradients, reverse, undo and redo passed");
  shapePage.once("dialog", dialog => dialog.accept("Outlines"));
  await shapePage.mouse.click(1090, 208);
  await waitFor(() => hasCommand(cmd => cmd.Rename?.[1] === "Outlines"), "rename");
  await shapePage.mouse.click(1170, 208);
  await waitFor(() => hasCommand(cmd => cmd.ChangeLayer?.[1]?.Duplicate), "duplicate");
  await shapePage.screenshot({ path: "results/layers.png" });
  await shapePage.mouse.click(1080, 173);
  await waitFor(() => hasCommand(cmd => cmd.ChangeLayer?.[1]?.Lock === true), "lock");
  const sentCount = shapeClient.sent.length;
  for (const key of ["Control+a", "h", "Control+x", "Delete", "Control+v", "Escape", "g"]) {
    await shapePage.keyboard.press(key);
  }
  await line(shapePage, 680);
  assert.equal(shapeClient.sent.length, sentCount, "locked layer should reject edits");
  await shapePage.mouse.click(1080, 173);
  await waitFor(() => hasCommand(cmd => cmd.ChangeLayer?.[1]?.Lock === false), "unlock");
  const beforeMenu = shapeClient.sent.length;
  await shapePage.mouse.click(1240, 173);
  await shapePage.keyboard.press("Escape");
  assert.equal(shapeClient.sent.length, beforeMenu, "cancelling a blend choice should stay local");
  for (const [mode, column, row] of [
    ["Multiply", 1, 0], ["Screen", 0, 1], ["Overlay", 1, 1],
    ["Darken", 0, 2], ["Lighten", 1, 2], ["Add", 0, 3], ["Subtract", 1, 3],
    ["HardLight", 0, 4], ["PinLight", 1, 4], ["Difference", 0, 5], ["Normal", 0, 0],
  ]) {
    const before = shapeClient.sent.length;
    await shapePage.mouse.click(1240, 173);
    await shapePage.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
    await shapePage.mouse.click(1110 + column * 106, 102 + row * 30);
    await waitFor(() => hasCommand(cmd => cmd.ChangeLayer?.[1]?.Blend === mode), mode);
    assert.equal(shapeClient.sent.length, before + 1, "choosing one blend should send one batch");
    await sameCanvas(shapeClient, shapeObserver, mode);
  }
  shapePage.once("dialog", dialog => dialog.accept());
  await shapePage.mouse.click(1240, 208);
  await waitFor(() => hasCommand(cmd => cmd.ChangeLayer?.[1]?.MergeDown === 0), "merge");
  await sameCanvas(shapeClient, shapeObserver, "layer merge");
  console.log("Rename, duplicate, lock, blend modes and merge passed");
  await shapePage.setViewportSize({ width: 768, height: 700 });
  await shapePage.screenshot({ path: "results/panels.png" });
  console.log("Line, rectangle, ellipse and room sync passed");
  console.log("Room isolation passed");
}

try {
  const url = await startServer();
  browser = await chromium.launch({ channel: "chrome" });
  const graphics = process.argv.includes("--renderer");
  const first = await open(url, true, graphics ? "webgl2" : null);
  const address = new URL(first.page.url());
  address.searchParams.delete("renderer");
  const room = address.href;
  assert.match(room, /[?]room=/);
  const second = await open(room, false, graphics ? "auto" : null);
  await waitFor(() => ready(first) && ready(second), "room handshake");
  if (!graphics) {
    for (const peer of [first, second]) {
      assert.equal(await peer.page.evaluate(() => !!document.querySelector("canvas").getContext("webgl2")), true);
    }
  }
  if (graphics) {
    await exerciseRenderer(url, room, first, second);
  } else if (process.argv.includes("--pen") || process.argv.includes("--pen-traffic")) {
    await exercisePen(first, second, waitFor, sameCanvas, database, process.argv.includes("--pen-traffic"));
  } else if (process.argv.includes("--realtime")) {
    await realtime(first, second);
  } else {
    await exerciseRooms(url, room, first, second);
  }
  assert.deepEqual(errors, []);
} finally {
  await browser?.close();
  server?.kill();
}
