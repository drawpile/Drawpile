// SPDX-License-Identifier: GPL-3.0-or-later
// Sample only the Chrome instance Playwright launched, never the user's
// other profiles. Working sets can double-count shared pages on Windows.
import { spawn } from "node:child_process";
import { readFile } from "node:fs/promises";
import { createInterface } from "node:readline";

function windowsSampler() {
  const child = spawn("powershell.exe", ["-NoProfile", "-NonInteractive", "-Command", `
    while ($null -ne ($line = [Console]::ReadLine())) {
      foreach ($id in $line.Split(',')) {
        try {
          $p = [Diagnostics.Process]::GetProcessById([int]$id)
          [Console]::WriteLine(('{0} {1} {2}' -f $id, $p.WorkingSet64, $p.PrivateMemorySize64))
          $p.Dispose()
        } catch {}
      }
      [Console]::WriteLine('done')
    }`], {stdio: ["pipe", "pipe", "inherit"], windowsHide: true});
  const lines = createInterface({input: child.stdout})[Symbol.asyncIterator]();
  child.on("error", err => console.warn("Chrome sampler unavailable", err.message));
  child.stdin.on("error", () => {});
  return {
    async read(ids) {
      if (child.stdin.destroyed) return [];
      child.stdin.write(ids.join(",") + "\n");
      const rows = [];
      for (;;) {
        const {done, value} = await lines.next();
        if (done || value === "done") return rows;
        const [id, rssBytes, privateBytes] = value.split(" ").map(Number);
        if (rssBytes > 0 && privateBytes > 0) rows.push({id, rssBytes, privateBytes});
      }
    },
    close() { child.stdin.end(); child.kill(); },
  };
}

async function linuxSampler(ids) {
  return (await Promise.all(ids.map(async id => {
    try {
      const raw = await readFile("/proc/" + id + "/smaps_rollup", "utf8");
      const bytes = key => Number(raw.match(new RegExp("^" + key + ": +([0-9]+)", "m"))?.[1]) * 1024;
      const rssBytes = bytes("Rss"), pssBytes = bytes("Pss");
      if (rssBytes > 0 && pssBytes > 0) return {id, rssBytes, pssBytes};
    } catch { /* renderer exited or procfs not accessible */ }
  }))).filter(Boolean);
}

export async function browserMemory(browser) {
  const session = await browser.newBrowserCDPSession();
  const sampler = process.platform === "win32" ? windowsSampler()
    : {read: process.platform === "linux" ? linuxSampler : async () => [], close() {}};
  return {
    async sample() {
      const {processInfo} = await session.send("SystemInfo.getProcessInfo");
      const active = processInfo.filter(p => Number.isSafeInteger(p.id) && p.id > 0);
      const rows = await sampler.read(active.map(p => p.id));
      if (!rows.length) return null;
      const processes = rows.map(row => {
        const {type, cpuTime} = active.find(p => p.id === row.id);
        return {...row, type, cpuTime};
      });
      const sum = key => processes.length === active.length && processes.every(p => Number.isFinite(p[key]))
        ? processes.reduce((n, p) => n + p[key], 0) : null;
      return {rssBytes: sum("rssBytes"), privateBytes: sum("privateBytes"), pssBytes: sum("pssBytes"),
        expected: active.length, processes};
    },
    async close() { sampler.close(); await session.detach(); },
  };
}
