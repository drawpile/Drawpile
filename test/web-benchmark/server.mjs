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
  ".css": "text/css",
  ".svg": "image/svg+xml",
  ".ico": "image/x-icon",
  ".bundle": "application/octet-stream",
};

export async function serve(root) {
  const files = new Map();
  const hashes = {};
  const html = await readFile(join(root, "index.html"), "utf8");
  const client = html.includes('data-client="rust"') ? "rust" : "qt";
  const assets = client === "rust"
    ? ["drawpile.js", "drawpile_bg.wasm", "export-worker.js"]
    : ["init.js", "qtloader.js", "drawpile.js", "drawpile.wasm", "assets.bundle",
       "drawpile.worker.js", "drawpile.css", "drawpile.svg", "favicon.ico"];
  for (const name of ["index.html", ...assets]) {
    let body;
    try {
      body = await readFile(join(root, name));
    } catch (error) {
      if (error.code === "ENOENT" && ["drawpile.worker.js", "favicon.ico", "export-worker.js"].includes(name)) continue;
      throw error;
    }
    hashes[name] = createHash("sha256").update(body).digest("hex");
    // The fork's assets.bundle is already compressed internally.
    const gzip = [".js", ".wasm", ".css", ".html", ".svg"].includes(extname(name));
    files.set(name, {
      body: gzip ? gzipSync(body, { level: 6 }) : body,
      headers: {
        "Content-Type": types[extname(name)],
        ...(gzip && { "Content-Encoding": "gzip" }),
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
