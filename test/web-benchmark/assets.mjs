// SPDX-License-Identifier: GPL-3.0-or-later
// Compare idle RSS with the very same dist files and fresh databases.
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { mkdirSync, mkdtempSync, readFileSync, statSync } from "node:fs";
import { resolve } from "node:path";
import { setTimeout as delay } from "node:timers/promises";
import { fileURLToPath } from "node:url";
import { monitorMemory } from "./server-memory.mjs";

const cwd = fileURLToPath(new URL("../../src/web/", import.meta.url));
mkdirSync("results", { recursive: true });
const database = resolve(mkdtempSync("results/assets-"), "test.redb");
const executable = process.env.DRAWPILE_SERVER || "target/release/server";
const server = spawn(executable, [], {
  cwd, env: { ...process.env, DRAWPILE_ADDR: "127.0.0.1:0", DRAWPILE_DB: database },
  stdio: ["ignore", "pipe", "inherit"], windowsHide: true,
});
let memory;
try {
  const [line] = await once(server.stdout, "data", {signal: AbortSignal.timeout(10000)});
  const url = line.toString().trim();
  memory = monitorMemory(server.pid);
  await delay(1500);
  console.log({ executable, idle: memory.read() });
  const name = "drawpile_bg.wasm";
  const file = resolve(cwd, "dist", name);
  const wasm = readFileSync(file);
  const asset = url + "/" + name;
  const gzip = { "Accept-Encoding": "gzip" };
  const first = await fetch(asset, {headers: gzip});
  assert.equal(first.status, 200);
  assert.equal(first.headers.get("Content-Encoding"), "gzip");
  assert.equal(Number(first.headers.get("Content-Length")), statSync(file + ".gz").size);
  assert(Buffer.from(await first.arrayBuffer()).equals(wasm));
  const etag = first.headers.get("ETag");
  if (!process.argv.includes("--baseline")) assert(etag);
  const repeat = await fetch(asset, {headers: {...gzip, "If-None-Match": etag ?? '"missing"'}});
  const repeatBytes = (await repeat.arrayBuffer()).byteLength;
  if (etag) {
    assert.equal(repeat.status, 304);
    assert.equal(repeatBytes, 0);
    assert.equal(repeat.headers.get("ETag"), etag);
    assert.equal(repeat.headers.get("Vary"), "Accept-Encoding");
    assert.equal(repeat.headers.get("Cross-Origin-Opener-Policy"), "same-origin");
  }
  const plain = await fetch(asset, {headers: {"Accept-Encoding": "identity", "If-None-Match": etag ?? '"missing"'}});
  assert.equal(plain.status, 200);
  assert.equal(plain.headers.get("Content-Encoding"), null);
  assert(Buffer.from(await plain.arrayBuffer()).equals(wasm));
  console.log({ raw: wasm.length, gzip: statSync(file + ".gz").size, repeatStatus: repeat.status,
    repeatWireBody: repeat.status === 304 ? 0 : Number(repeat.headers.get("Content-Length")) });
} finally {
  memory?.close();
  server.kill();
}
