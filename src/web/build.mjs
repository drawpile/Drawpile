// SPDX-License-Identifier: GPL-3.0-or-later
import { execFileSync } from "node:child_process";
import { copyFileSync, readFileSync, writeFileSync } from "node:fs";
import { gzipSync } from "node:zlib";
import { fileURLToPath } from "node:url";
import { createFrameClock } from "./frame-clock.mjs";

const cwd = fileURLToPath(new URL(".", import.meta.url));
execFileSync("wasm-pack", [
  "build", "--release", "--target", "web", "--out-dir", "dist", "--out-name", "drawpile",
  "--no-opt", "--no-pack", "--no-typescript", ".", "--locked",
], { cwd, stdio: "inherit", env: { ...process.env, RUSTUP_TOOLCHAIN: "1.100.1" } });
// Route the paired web-sys imports through a private clock. Fail the build
// if a wasm-bindgen update changes either call site.
const glue = new URL("dist/drawpile.js", import.meta.url);
let source = readFileSync(glue, "utf8");
for (const op of ["request", "cancel"]) {
  const call = `arg0.${op}AnimationFrame(arg1)`;
  if (source.split(call).length !== 2) throw Error("Unexpected WASM binding for " + call);
  source = source.replace(call, `drawpileFrames.${op}(arg0, arg1)`);
}
writeFileSync(glue, `${source}\nconst drawpileFrames = (${createFrameClock})();\n`);
for (const name of ["index.html", "export-worker.js", "history.js"]) {
  copyFileSync(new URL(name, import.meta.url), new URL("dist/" + name, import.meta.url));
}
for (const name of ["drawpile.js", "drawpile_bg.wasm", "export-worker.js", "history.js"]) {
  const file = new URL("dist/" + name, import.meta.url);
  writeFileSync(new URL("dist/" + name + ".gz", import.meta.url), gzipSync(readFileSync(file)));
}
