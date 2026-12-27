// SPDX-License-Identifier: GPL-3.0-or-later
import { createServer } from "node:http";
import { readFile } from "node:fs/promises";
import { extname, join } from "node:path";
import { gzipSync } from "node:zlib";
import { createHash } from "node:crypto";

const types = {
  ".html": "text/html; charset=utf-8",
  ".js": "text/javascript",
  ".wasm": "application/wasm",
};

export async function serve(root) {
  const files = new Map();
  const hashes = {};
  const html = await readFile(join(root, "index.html"), "utf8");
  if (!html.includes('data-client="rust"')) throw new Error("Expected the Rust Web build");
  const client = "rust";
  const assets = ["drawpile.js", "drawpile_bg.wasm", "export-worker.js"];
  if (html.includes('"./history.js"')) assets.push("history.js");
  for (const name of ["index.html", ...assets]) {
    let body;
    try {
      body = await readFile(join(root, name));
    } catch (error) {
      if (error.code === "ENOENT" && name === "export-worker.js") continue;
      throw error;
    }
    hashes[name] = createHash("sha256").update(body).digest("hex");
    files.set(name, {
      body: gzipSync(body, { level: 6 }),
      headers: {
        "Content-Type": types[extname(name)],
        "Content-Encoding": "gzip",
      },
    });
  }
  const server = createServer((req, res) => {
    const name = req.url.split("?")[0].slice(1) || "index.html";
    const file = files.get(name);
    if (!file) return res.writeHead(404).end();
    res.writeHead(200, {
      "Cross-Origin-Opener-Policy": "same-origin",
      "Cross-Origin-Embedder-Policy": "require-corp",
      "Cache-Control": "no-store",
      ...file.headers,
    });
    res.end(file.body);
  });
  await new Promise((resolve, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolve);
  });
  return { server, hashes, client, url: `http://127.0.0.1:${server.address().port}/` };
}
