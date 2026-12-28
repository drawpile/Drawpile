// SPDX-License-Identifier: GPL-3.0-or-later
// Guard the active dependency graphs, not every platform in Cargo.lock.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { readdirSync, readFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { gunzipSync } from "node:zlib";
import { createFrameClock } from "./frame-clock.mjs";

const cwd = fileURLToPath(new URL(".", import.meta.url));
if (process.argv.includes("--sources")) {
  const workspace = fileURLToPath(new URL("../../", import.meta.url));
  const files = execFileSync("git", ["ls-files", "-z"], { cwd: workspace, encoding: "utf8" })
    .split("\0").filter(Boolean);
  const native = files.filter(path =>
    /(?:^|\/)CMakeLists\.txt$|\.(?:cmake|c|cc|cpp|cxx|m|mm|h|hh|hpp|hxx|a|obj|o|lib|dll|so|dylib|wasm(?:\.gz)?)$/i.test(path));
  assert.deepEqual(native, [], "Review tracked native sources or binaries: " + native.join(", "));
  console.log("Checked tracked files for native sources, CMake and prebuilt WASM");
}
const inspected = new Set();
const reviewedTools = new Map([
  ["qoi v0.4.1", /^ext\/qoi\/(?:qoi\.h|qoi(?:bench|conv|fuzz)\.c)$/],
  ["ttf-parser v0.25.1", /^testing-tools\/font-view\/(?:main\.cpp|(?:freetypefont|glyph|glyphsview|harfbuzzfont|mainwindow|ttfparserfont)\.(?:h|cpp))$/],
]);

function inspectSources(target, features, tree) {
  // Metadata alone includes packages that are not built for this target.
  const active = new Set(tree.trim().split(/\r?\n/).map(line => line.split(" ").slice(0, 2).join(" ")));
  const metadata = JSON.parse(execFileSync("cargo", [
    "+1.100.1", "metadata", "--format-version", "1", "--offline", "--locked",
    "--filter-platform", target, ...features,
  ], { cwd, encoding: "utf8", maxBuffer: 32 * 1024 * 1024 }));
  let scripts = 0;
  let tools = 0;
  for (const pkg of metadata.packages) {
    const key = pkg.name + " v" + pkg.version;
    if (!active.has(key) || inspected.has(pkg.id)) continue;
    inspected.add(pkg.id);
    const build = pkg.targets.some(t => t.kind.includes("custom-build"));
    if (build) scripts++;
    const root = dirname(pkg.manifest_path);
    const local = root === dirname(fileURLToPath(new URL("Cargo.toml", import.meta.url)));
    const renderer = key === "gpui_renderer_wgpu v0.3.0"
      && root === join(cwd, "../../vendor/gpui_renderer_wgpu");
    assert(local || renderer || pkg.source?.startsWith("registry+"), "Review new source " + pkg.id);
    const paths = local
      ? [...readdirSync(root), ...readdirSync(join(root, "src"), { recursive: true })]
      : readdirSync(root, { recursive: true });
    for (const path of paths) {
      if (!/\.(?:c|cc|cpp|cxx|m|mm|h|hh|hpp|hxx|a|obj|o|lib|dll|so|dylib|wasm)$/i.test(path)) continue;
      const name = path.replaceAll("\\", "/");
      assert(!build && !pkg.links && reviewedTools.get(key)?.test(name),
        "Review native or prebuilt file " + key + "/" + name);
      tools++;
    }
  }
  for (const pkg of metadata.packages) active.delete(pkg.name + " v" + pkg.version);
  assert.deepEqual([...active], [], "Cargo metadata missed active packages");
  console.log(target + ": cumulative packages " + inspected.size +
    ", new build scripts " + scripts + ", reviewed tool files " + tools);
}
const graphs = [["wasm32-unknown-unknown", [], ["js-sys", "web-sys"]]];

for (const [target, features, bindings] of graphs) {
  const tree = execFileSync("cargo", [
    "+1.100.1", "tree", "--offline", "--locked", "--target", target,
    "--edges", "normal,build", "--prefix", "none", "--format", "{p}", ...features,
  ], { cwd, encoding: "utf8" });
  const names = new Set(tree.trim().split(/\r?\n/).map(line => line.split(" ")[0]));
  assert(names.has("gpui"), `Missing GPUI for ${target}`);
  assert(names.has("gpui_platform_web"), "Missing GPUI browser backend");
  assert(![...names].some(name => /^(gpui_platform_windows|gpui_renderer_d3d11|windows|windows-sys)$/.test(name)),
    "Native desktop dependency in WASM build");
  const review = [...names].filter(name =>
    !bindings.includes(name) &&
    /^(cc|cmake|cxx|cxx-build|bindgen|autotools|pkg-config|vcpkg|.*[-_](sys|src))$/.test(name)
  );
  assert.deepEqual(review, [], `Review native dependencies for ${target}: ${review.join(", ")}`);
  if (process.argv.includes("--sources")) inspectSources(target, features, tree);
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
assert(glue.includes(createFrameClock.toString()) && glue.includes("drawpileFrames.request(")
  && glue.includes("drawpileFrames.cancel("), "Rebuild the WASM bindings with the current frame clock");
assert(glue.equals(gunzipSync(readFileSync(new URL("drawpile.js.gz", dist)))));
const mod = new WebAssembly.Module(wasm);
assert.deepEqual([...new Set(WebAssembly.Module.imports(mod).map(entry => entry.module))], ["./drawpile_bg.js"]);
for (const name of ["start", "encode_image", "history_buffer_bytes", "history_allocated_bytes", "history_offloaded_bytes", "history_restored_blocks"]) {
  assert(WebAssembly.Module.exports(mod).some(entry => entry.name === name && entry.kind === "function"), name);
}
for (const name of ["export-worker.js", "history.js"]) {
  const asset = readFileSync(new URL(name, dist));
  assert(asset.equals(readFileSync(new URL(name, import.meta.url))));
  assert(asset.equals(gunzipSync(readFileSync(new URL(name + ".gz", dist)))));
}
console.log("Verified wasm-bindgen imports, UI and image exports, worker and gzip payloads");
