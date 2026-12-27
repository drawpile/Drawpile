// SPDX-License-Identifier: GPL-3.0-or-later
// Isolate the cost of the IndexedDB bridge without canvas or shader caches.
import { chromium } from "playwright-core";
import { fileURLToPath } from "node:url";
import { mkdirSync, mkdtempSync, writeFileSync } from "node:fs";
import { setTimeout as delay } from "node:timers/promises";
import { serve } from "./server.mjs";
import { browserMemory } from "./browser-memory.mjs";

mkdirSync("results", {recursive: true});
const path = mkdtempSync("results/history-");
const { server, url, hashes } = await serve(fileURLToPath(new URL("../../src/web/dist", import.meta.url)));
console.log(path);
try {
  for (const persistent of [false, true]) {
    const profile = persistent ? await chromium.launchPersistentContext("", {channel: "chrome"}) : null;
    const browser = profile ? profile.browser() : await chromium.launch({channel: "chrome"});
    const page = profile?.pages()[0] ?? await browser.newPage();
    const meter = await browserMemory(browser);
    const sample = async () => {
      await delay(1250);
      const result = await meter.sample();
      const parent = result.processes.find(p => p.type === "browser");
      const key = result.privateBytes ? "privateBytes" : "pssBytes";
      console.log(persistent, key, result[key], parent[key]);
      return result;
    };
    try {
      await page.goto(url);
      const before = await sample();
      const writes = await page.evaluate(async () => {
        let seed = 129;
        const times = [];
        for (let round = 0; round < 128; round++) {
          const pages = Array.from({length: 40}, (_, i) => {
            const words = new Uint32Array(i < 32 ? 1024 : 4096);
            for (let j = 0; j < words.length; j++) {
              seed ^= seed << 13; seed ^= seed >>> 17; seed ^= seed << 5;
              words[j] = seed;
            }
            return new Uint8Array(words.buffer);
          });
          const keys = pages.map((_, i) => 40 * round + i + 1);
          const start = performance.now();
          if (!await window.drawpileStorePages(keys, pages)) throw Error("IDB write failed");
          times.push(performance.now() - start);
          if (round % 16 === 0) {
            const copies = await window.drawpileLoadPages(keys);
            for (const [i, data] of pages.entries()) {
              if (copies[i].length !== data.length || !data.every((v, j) => v === copies[i][j])) {
                throw Error("IDB readback mismatch");
              }
            }
          }
        }
        return times;
      });
      const after = await sample();
      const usage = await page.evaluate(async () => (await navigator.storage.estimate()).usageDetails);
      await page.evaluate(async () => {
        const ids = [8000, 8001, 8002, 8003];
        const pages = ids.map((id, i) => new Uint8Array(16000 - i).fill(id & 255));
        if (!await window.drawpileStorePages(ids, pages)) throw Error("Compressible write failed");
        const order = [2, 0, 3, 2];
        const copies = await window.drawpileLoadPages(order.map(i => ids[i]));
        for (const [i, data] of copies.entries()) {
          const source = pages[order[i]];
          if (data.buffer.byteLength !== source.length || !source.every((v, j) => v === data[j])) {
            throw Error("Compressed page readback mismatch");
          }
        }
        window.drawpileDropPage(ids[0]);
        const [remaining] = await window.drawpileLoadPages([ids[2]]);
        if (remaining[0] !== pages[2][0]) throw Error("Adjacent compressed page lost");
      });
      // Dropping the first slot must not delete the rest of a shared record.
      await page.evaluate(async () => {
        const [original] = await window.drawpileLoadPages([2]);
        window.drawpileDropPage(1);
        await new Promise(resolve => setTimeout(resolve, 1200));
        const [other, copy] = await window.drawpileLoadPages([40, 2]);
        if (other.length !== 16384 || !original.every((v, i) => v === copy[i])) {
          throw Error("adjacent page lost after deletion");
        }
      });
      const record = {hash: hashes["history.js"], version: browser.version(), persistent, before, after, writes, usage};
      writeFileSync(path + "/" + (persistent ? "profile" : "private") + ".json", JSON.stringify(record));
      console.log(usage, "ms p95", writes.sort((a, b) => a-b)[121]);
    } finally {
      await meter.close();
      await (profile ?? browser).close();
    }
  }
} finally { server.close(); }
