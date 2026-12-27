// SPDX-License-Identifier: GPL-3.0-or-later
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

// Store small pages together to limit the number of IndexedDB records.
// Only retain offsets in the page directory.
const directory = new Map();
window.drawpileStorePages = async (ids, pages) => {
  if (failed) return false;
  try {
    const groups = [];
    await transaction("readwrite", store => {
      for (let i = 0; i < pages.length;) {
        let end = i + 1, bytes = pages[i].byteLength;
        while (end < pages.length && bytes + pages[end].byteLength <= 64 * 1024) {
          bytes += pages[end++].byteLength;
        }
        store.put(pages.slice(i, end), ids[i]);
        groups.push({key: ids[i], first: i, refs: end - i});
        i = end;
      }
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
  return parts.map(({group, slot}) => requests.get(group).result[slot]);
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
