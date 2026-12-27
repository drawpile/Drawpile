// SPDX-License-Identifier: GPL-3.0-or-later
import { execFileSync } from "node:child_process";
import { copyFileSync, readFileSync, writeFileSync } from "node:fs";
import { gzipSync } from "node:zlib";
import { fileURLToPath } from "node:url";

const cwd = fileURLToPath(new URL(".", import.meta.url));
execFileSync("wasm-pack", [
  "build", "--release", "--target", "web", "--out-dir", "dist", "--out-name", "drawpile",
  "--no-opt", "--no-pack", "--no-typescript", ".", "--locked",
], { cwd, stdio: "inherit", env: { ...process.env, RUSTUP_TOOLCHAIN: "1.100.1" } });
for (const name of ["index.html", "export-worker.js", "history.js"]) {
  copyFileSync(new URL(name, import.meta.url), new URL("dist/" + name, import.meta.url));
}
for (const name of ["drawpile.js", "drawpile_bg.wasm", "export-worker.js", "history.js"]) {
  const file = new URL("dist/" + name, import.meta.url);
  writeFileSync(new URL("dist/" + name + ".gz", import.meta.url), gzipSync(readFileSync(file)));
}
