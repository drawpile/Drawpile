// SPDX-License-Identifier: GPL-3.0-or-later
import assert from "node:assert/strict";
import { test } from "node:test";
import { readFileSync } from "node:fs";
import { runInNewContext } from "node:vm";

function cache(compression = true) {
  const window = compression ? {CompressionStream, DecompressionStream} : {};
  const script = readFileSync(new URL("../../src/web/history.js", import.meta.url), "utf8");
  runInNewContext(script, {window, Response, CompressionStream, DecompressionStream, Uint8Array});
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
