// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import { test } from "node:test";
import { readFileSync } from "node:fs";
import { runInNewContext } from "node:vm";

function cache(compression = true, globals = {}) {
  const window = {drawpileYield: async () => {}};
  if (compression) Object.assign(window, {CompressionStream, DecompressionStream});
  const script = readFileSync(new URL("../../src/web/history.js", import.meta.url), "utf8");
  runInNewContext(script, {window, Response, TransformStream, CompressionStream, DecompressionStream,
    Uint8Array, performance, ...globals});
  return window;
}

const parts = [new Uint8Array(103001).fill(19), Uint8Array.of(5), new Uint8Array(12345).fill(7)];
const sizes = parts.map(p => p.length);
function source() {
  const data = Buffer.concat(parts);
  return new ReadableStream({start(sink) {
    // A packet straddles chunks and a single chunk can hold several packets.
    sink.enqueue(data.subarray(0, 17));
    sink.enqueue(data.subarray(17));
    sink.close();
  }});
}

for (const compression of [false, true]) {
  test(compression ? "stream deflated checkpoint" : "read old uncompressed checkpoint", async () => {
    const response = cache(compression).drawpileCheckpointResponse(source());
    assert.equal(response.headers.get("x-drawpile-codec"), compression ? "deflate" : null);
    const out = [];
    await cache().drawpileReadCheckpoint(response, sizes, packet => out.push(packet));
    assert.deepEqual(out, parts);
    assert(out.every(p => p.byteLength === p.buffer.byteLength));
  });
}

test("reject bad cache headers, lengths, deflate streams and invalid layers", async () => {
  const {drawpileCheckpointResponse: save, drawpileReadCheckpoint: read} = cache();
  const packet = () => save(source());
  await assert.rejects(read(packet(), [1], () => true), /Oversized/);
  await assert.rejects(read(packet(), [...sizes, 1], () => true), /Truncated/);
  await assert.rejects(read(packet(), sizes, () => false), /Invalid checkpoint packet/);
  const bad = packet();
  bad.headers.set("x-drawpile-codec", "unknown");
  await assert.rejects(read(bad, sizes, () => true), /Unknown/);
  const corrupt = new Response(Uint8Array.of(1, 2), {headers: {"x-drawpile-codec": "deflate"}});
  await assert.rejects(read(corrupt, sizes, () => true));
});

test("expiry rechecks replacement entries under the writer lock", async () => {
  let now = 1000, deadline, timer, current, locked = false;
  const locks = {async request(name, run) {
    assert.equal(name, "drawpile-checkpoint-v18");
    locked = true;
    try { await run(); } finally { locked = false; }
  }};
  const api = cache(true, {navigator: {locks}, Date: {now: () => now},
    setTimeout(callback, delay) { timer = callback; deadline = now + delay; },
    clearTimeout() { timer = undefined; }});
  const store = {
    put(key, value) { assert(locked); current = value; },
    match() { assert(locked); return current; },
    delete() { assert(locked); current = undefined; },
  };
  const write = () => api.drawpilePutCheckpoint(store, "entry",
    new Response("", {headers: {"x-drawpile-time": String(now)}}));
  const ttl = 900000;
  await write();
  api.drawpileExpireCheckpoint(store, "entry", now, ttl);
  assert.equal(deadline, now + ttl);
  now += 500;
  await write(); // another tab replaced the checkpoint
  now = deadline;
  timer();
  await new Promise(setImmediate);
  assert(current);
  assert.equal(deadline, now + 500);
  now = deadline;
  timer();
  await new Promise(setImmediate);
  assert.equal(current, undefined);
});
