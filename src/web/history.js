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

window.drawpileStorePages = async (ids, pages) => {
  if (failed) return false;
  try {
    await transaction("readwrite", store => {
      ids.forEach((key, i) => store.put(pages[i], key));
    });
    return true;
  } catch (error) {
    failed = true;
    console.warn("Keeping history in memory", error);
    return false;
  }
};
window.drawpileLoadPages = async ids => {
  const requests = await transaction("readonly", store => ids.map(id => store.get(id)));
  return requests.map(op => op.result);
};
let discarded = [];
window.drawpileDropPage = id => {
  if (discarded.push(id) === 1) setTimeout(() => {
    const ids = discarded;
    discarded = [];
    transaction("readwrite", store => ids.forEach(key => store.delete(key))).catch(() => {});
  }, 1000);
};
