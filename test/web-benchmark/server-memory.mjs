// SPDX-License-Identifier: GPL-3.0-or-later
// Avoid spawning a synchronous shell in the timing-sensitive sender loop.
import { spawn } from "node:child_process";
import { readFileSync } from "node:fs";
import { createInterface } from "node:readline";

function linuxMemory(pid) {
  try {
    const status = readFileSync("/proc/" + pid + "/status", "utf8");
    const rssBytes = Number(/^VmRSS:\s+(\d+) kB/m.exec(status)?.[1]) * 1024;
    const peakBytes = Number(/^VmHWM:\s+(\d+) kB/m.exec(status)?.[1]) * 1024;
    if (rssBytes && peakBytes) return { rssBytes, peakBytes, ageMs: 0 };
  } catch {
    // Process has exited or procfs is unavailable.
  }
  return null;
}

export function monitorMemory(pid) {
  if (!Number.isSafeInteger(pid) || pid <= 0) throw new Error("Missing server PID");
  if (process.platform !== "win32") {
    return { read: () => process.platform === "linux" ? linuxMemory(pid) : null, close() {} };
  }
  const child = spawn("powershell.exe", ["-NoProfile", "-NonInteractive", "-Command",
    "$p = Get-Process -Id " + pid + " -ErrorAction Stop; " +
    "while (!$p.HasExited) { $p.Refresh(); " +
    "[Console]::WriteLine(('{0} {1}' -f $p.WorkingSet64, $p.PeakWorkingSet64)); " +
    "Start-Sleep -Milliseconds 1000 }"],
    { stdio: ["ignore", "pipe", "inherit"], windowsHide: true });
  let latest;
  child.on("error", error => console.warn("Memory sampling unavailable:", error.message));
  const lines = createInterface({ input: child.stdout });
  lines.on("line", line => {
    const [rssBytes, peakBytes] = line.trim().split(" ").map(Number);
    if (rssBytes > 0 && peakBytes > 0) latest = { rssBytes, peakBytes, at: performance.now() };
  });
  return {
    read() {
      if (!latest) return null;
      const { rssBytes, peakBytes, at } = latest;
      const ageMs = Math.round(performance.now() - at);
      return ageMs <= 2500 ? { rssBytes, peakBytes, ageMs } : null;
    },
    close() {
      lines.close();
      child.kill();
    },
  };
}
