// SPDX-License-Identifier: GPL-3.0-or-later
// Cache Storage may be memory backed. Compress the checkpoint as it drains
// and keep accepting uncompressed entries from older clients.
const codecHeader = "x-drawpile-codec";
// Timer callbacks can run late in hidden tabs. Serialize the conditional
// delete with replacement writes, and always recheck the current entry.
const checkpointLock = "drawpile-checkpoint-v18";
let expiry;
window.drawpileExpireCheckpoint = (cache, key, saved, ttl) => {
  if (!navigator.locks) return;
  const delay = saved + ttl - Date.now();
  if (!Number.isFinite(delay) || delay > ttl) return;
  clearTimeout(expiry);
  expiry = setTimeout(() => {
    navigator.locks.request(checkpointLock, async () => {
      const current = await cache.match(key);
      if (!current) return;
      const time = Number(current.headers.get("x-drawpile-time"));
      if (Date.now() - time >= ttl) await cache.delete(key);
      else window.drawpileExpireCheckpoint(cache, key, time, ttl);
    }).catch(() => {});
  }, Math.max(0, delay));
};

window.drawpilePutCheckpoint = async (cache, key, response) => {
  const save = () => cache.put(key, response);
  if (navigator.locks) await navigator.locks.request(checkpointLock, save);
  else await save();
};

window.drawpileCheckpointResponse = stream => {
  if (!window.CompressionStream || !window.DecompressionStream) return new Response(stream);
  // A stream can drain a whole snapshot in a chain of microtasks. Let
  // queued WebSocket input and presentation run between compression bursts.
  let deadline = 0;
  const paced = stream.pipeThrough(new TransformStream({
    async transform(chunk, controller) {
      if (performance.now() >= deadline) {
        await window.drawpileYield();
        deadline = performance.now() + 3;
      }
      controller.enqueue(chunk);
    },
  }));
  return new Response(paced.pipeThrough(new CompressionStream("deflate")), {
    headers: {[codecHeader]: "deflate"},
  });
};

// Rust bounds the sum and count before we allocate. Only hand over complete
// packets, never an oversized backing buffer shared with subsequent layers.
window.drawpileReadCheckpoint = async (response, lengths, accept) => {
  const codec = response.headers.get(codecHeader);
  if (codec !== null && codec !== "deflate") throw Error("Unknown checkpoint encoding");
  const stream = codec ? response.body.pipeThrough(new DecompressionStream(codec)) : response.body;
  const reader = stream.getReader();
  let index = 0, packet, offset = 0, deadline = performance.now() + 4;
  try {
    for (;;) {
      const {value, done} = await reader.read();
      if (done) break;
      for (let pos = 0; pos < value.length;) {
        if (index === lengths.length) throw Error("Oversized checkpoint");
        packet ??= new Uint8Array(lengths[index]);
        const n = Math.min(value.length - pos, packet.length - offset);
        packet.set(value.subarray(pos, pos + n), offset);
        offset += n;
        pos += n;
        if (offset === packet.length) {
          if (!accept(packet)) throw Error("Invalid checkpoint packet");
          index++;
          packet = undefined;
          offset = 0;
          if (index < lengths.length && performance.now() >= deadline) {
            await window.drawpileYield();
            deadline = performance.now() + 4;
          }
        }
      }
    }
    if (index !== lengths.length) throw Error("Truncated checkpoint");
  } finally {
    reader.cancel().catch(() => {});
  }
};

// Scratch space for a single connected replica. The server remains the
// authoritative copy. Never share uncommitted edits or identities across tabs.
const prefix = "drawpile-scratch-v1-";
let database, name, failed = false;
const request = operation => new Promise((resolve, reject) => {
  operation.onsuccess = () => resolve(operation.result);
  operation.onerror = () => reject(operation.error);
});

async function open() {
  if (!navigator.locks || !indexedDB.databases) throw Error("Scratch storage unavailable");
  name = prefix + crypto.randomUUID();
  return new Promise((resolve, reject) => {
    navigator.locks.request(name, async () => {
      // A crash can leave a scratch DB behind. Only reap it under its own
      // exclusive lock, so this never deletes another live tab's history.
      for (const entry of await indexedDB.databases()) {
        const key = entry.name;
        if (key?.startsWith(prefix) && key !== name) {
          navigator.locks.request(key, {ifAvailable: true}, lock =>
            lock && request(indexedDB.deleteDatabase(key))).catch(() => {});
        }
      }
      const op = indexedDB.open(name, 1);
      op.onupgradeneeded = () => op.result.createObjectStore("pages");
      const db = await request(op);
      resolve(db);
      await new Promise(release => {
        const finish = event => {
          if (event.persisted) return;
          removeEventListener("pagehide", finish);
          db.close();
          indexedDB.deleteDatabase(name);
          release();
        };
        addEventListener("pagehide", finish);
      });
    }).catch(reject);
  });
}

async function transaction(mode, submit) {
  const db = await (database ??= open());
  return new Promise((resolve, reject) => {
    const tx = db.transaction("pages", mode);
    tx.onabort = () => reject(tx.error ?? Error("History transaction aborted"));
    try {
      const result = submit(tx.objectStore("pages"));
      tx.oncomplete = () => resolve(result);
    } catch (error) {
      tx.abort();
      reject(error);
    }
  });
}

// Each page is already encoded separately. Deflating a group also captures
// repeated headers and offsets across pages. Keep incompressible data as-is.
const groupLimit = 64 * 1024;
function transform(chunks, codec) {
  // Avoid creating a browser-side Blob for every 64 KiB record.
  return new ReadableStream({
    start(controller) {
      for (const chunk of chunks) controller.enqueue(chunk);
      controller.close();
    }
  }).pipeThrough(codec);
}

async function encode(pages, bytes) {
  if (bytes < 4096 || bytes > groupLimit || !window.CompressionStream || !window.DecompressionStream) return pages;
  const stream = transform(pages, new CompressionStream("deflate"));
  const data = new Uint8Array(await new Response(stream).arrayBuffer());
  return data.length + 4 * pages.length + 128 < bytes
    ? {data, sizes: Uint32Array.from(pages, page => page.byteLength)} : pages;
}

async function decode(record, bytes) {
  if (Array.isArray(record)) return record;
  const {data, sizes} = record;
  if (bytes > groupLimit || sizes.reduce((sum, n) => sum + n, 0) !== bytes) throw Error("Invalid page directory");
  const reader = transform([data], new DecompressionStream("deflate")).getReader();
  const out = new Uint8Array(bytes);
  let pos = 0;
  try {
    for (;;) {
      const {value, done} = await reader.read();
      if (done) break;
      out.set(value, pos);
      pos += value.length;
    }
  } finally {
    reader.cancel().catch(() => {});
  }
  if (pos !== bytes) throw Error("Truncated history");
  pos = 0;
  // Rust retains and accounts for each restored buffer independently.
  return Array.from(sizes, size => {
    const start = pos;
    pos += size;
    return out.slice(start, pos);
  });
}

const directory = new Map();
window.drawpileStorePages = async (ids, pages) => {
  if (failed) return false;
  try {
    const groups = [];
    const records = [];
    // Prepare before opening the transaction. Awaiting a stream inside an
    // idle transaction would let IndexedDB commit only part of the sweep.
    for (let i = 0; i < pages.length;) {
      let end = i + 1, bytes = pages[i].byteLength;
      while (end < pages.length && bytes + pages[end].byteLength <= groupLimit) {
        bytes += pages[end++].byteLength;
      }
      records.push(await encode(pages.slice(i, end), bytes));
      groups.push({key: ids[i], first: i, refs: end - i, bytes});
      i = end;
    }
    await transaction("readwrite", store => {
      groups.forEach((group, index) => store.put(records[index], group.key));
    });
    for (const group of groups) {
      for (let slot = 0; slot < group.refs; slot++) directory.set(ids[group.first + slot], {group, slot});
    }
    return true;
  } catch (error) {
    failed = true;
    console.warn("Keeping history in memory", error);
    return false;
  }
};
window.drawpileLoadPages = async ids => {
  const parts = ids.map(id => directory.get(id));
  const requests = new Map();
  await transaction("readonly", store => {
    for (const {group} of parts) {
      if (!requests.has(group)) requests.set(group, store.get(group.key));
    }
  });
  const decoded = new Map();
  for (const [group, request] of requests) decoded.set(group, await decode(request.result, group.bytes));
  return parts.map(({group, slot}) => decoded.get(group)[slot]);
};
let discarded = [];
window.drawpileDropPage = id => {
  const entry = directory.get(id);
  if (!directory.delete(id) || --entry.group.refs) return;
  if (discarded.push(entry.group.key) === 1) setTimeout(() => {
    const ids = discarded;
    discarded = [];
    transaction("readwrite", store => ids.forEach(key => store.delete(key))).catch(() => {});
  }, 1000);
};
