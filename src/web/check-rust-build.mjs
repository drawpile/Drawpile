// SPDX-License-Identifier: GPL-3.0-or-later
// Guard the active dependency graphs, not every platform in Cargo.lock.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { readdirSync, readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { gunzipSync } from "node:zlib";

const cwd = fileURLToPath(new URL(".", import.meta.url));
const graphs = [
  ["wasm32-unknown-unknown", [], ["js-sys", "web-sys"]],
  ["x86_64-pc-windows-msvc", ["--features", "desktop"], ["windows-sys"]],
];

for (const [target, features, bindings] of graphs) {
  const tree = execFileSync("cargo", [
    "+1.100.1", "tree", "--offline", "--locked", "--target", target,
    "--edges", "normal,build", "--prefix", "none", "--format", "{p}", ...features,
  ], { cwd, encoding: "utf8" });
  const names = new Set(tree.trim().split(/\r?\n/).map(line => line.split(" ")[0]));
  assert(names.has("gpui"), `Missing GPUI for ${target}`);
  const review = [...names].filter(name =>
    !bindings.includes(name) &&
    /^(cc|cmake|cxx|cxx-build|bindgen|autotools|pkg-config|vcpkg|.*[-_](sys|src))$/.test(name)
  );
  assert.deepEqual(review, [], `Review native dependencies for ${target}: ${review.join(", ")}`);
  console.log(`${target}: ${names.size} distinct package names checked`);
}

const dist = new URL("./dist/", import.meta.url);
assert(readFileSync(new URL("index.html", dist)).equals(readFileSync(new URL("./index.html", import.meta.url))),
  "Rebuild the startup page before measuring renderer selection");
const binaries = readdirSync(dist).filter(name => /\.wasm(?:\.gz)?$/i.test(name)).sort();
assert.deepEqual(binaries, ["drawpile_bg.wasm", "drawpile_bg.wasm.gz"]);
const wasm = readFileSync(new URL("drawpile_bg.wasm", dist));
assert(wasm.equals(gunzipSync(readFileSync(new URL("drawpile_bg.wasm.gz", dist)))));
const glue = readFileSync(new URL("drawpile.js", dist));
assert(glue.equals(gunzipSync(readFileSync(new URL("drawpile.js.gz", dist)))));
const mod = new WebAssembly.Module(wasm);
assert.deepEqual([...new Set(WebAssembly.Module.imports(mod).map(entry => entry.module))], ["./drawpile_bg.js"]);
for (const name of ["start", "encode_image"]) {
  assert(WebAssembly.Module.exports(mod).some(entry => entry.name === name && entry.kind === "function"), name);
}
const worker = readFileSync(new URL("export-worker.js", dist));
assert(worker.equals(readFileSync(new URL("./export-worker.js", import.meta.url))));
assert(worker.equals(gunzipSync(readFileSync(new URL("export-worker.js.gz", dist)))));
console.log("Verified wasm-bindgen imports, UI and image exports, worker and gzip payloads");
