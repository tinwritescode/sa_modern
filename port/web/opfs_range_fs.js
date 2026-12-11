// OPFS + IndexedDB-fallback HTTP Range virtual filesystem for sa_modern WebAssembly.
// Streams large GTA:SA archives (gta3.img, gta_int.img, audio/sfx/*) in 256 KB aligned chunks
// instead of preloading gigabytes into browser RAM. Works on Chrome and Safari.
(function (root) {
  'use strict';

  const CHUNK_SIZE = 256 * 1024; // 256 KB aligned blocks
  const MAX_RAM_CHUNKS = 256;    // ~64 MB hot LRU in JS RAM
  const CACHE_DIR = 'sa_modern_v023_chunks';
  const IDB_NAME = 'sa_modern_v023_cache';
  const IDB_STORE = 'chunks';

  function fnv1aHex(str) {
    let h = 2166136261 >>> 0;
    for (let i = 0; i < str.length; i++) {
      h ^= str.charCodeAt(i);
      h = Math.imul(h, 16777619) >>> 0;
    }
    return h.toString(16).padStart(8, '0');
  }

  class PersistentChunkStore {
    constructor() {
      this.mode = 'none';
      this.opfsDir = null;
      this.idb = null;
    }

    async init() {
      // Prefer OPFS when createWritable() is available (Chrome & modern Safari).
      try {
        if (navigator.storage && navigator.storage.getDirectory) {
          const opfsRoot = await navigator.storage.getDirectory();
          const dir = await opfsRoot.getDirectoryHandle(CACHE_DIR, { create: true });
          const probe = await dir.getFileHandle('.probe', { create: true });
          if (typeof probe.createWritable === 'function') {
            const w = await probe.createWritable();
            await w.write(new Uint8Array([1]));
            await w.close();
            this.opfsDir = dir;
            this.mode = 'opfs';
            return;
          }
        }
      } catch (e) {
        // Fall back to IndexedDB (e.g. Safari private mode or older WebKit main thread)
      }

      try {
        this.idb = await new Promise((resolve, reject) => {
          const req = indexedDB.open(IDB_NAME, 1);
          req.onupgradeneeded = () => {
            if (!req.result.objectStoreNames.contains(IDB_STORE)) {
              req.result.createObjectStore(IDB_STORE);
            }
          };
          req.onsuccess = () => resolve(req.result);
          req.onerror = () => reject(req.error);
        });
        this.mode = 'idb';
      } catch (e) {
        this.mode = 'memory-only';
      }
    }

    async get(key) {
      if (this.mode === 'opfs') {
        try {
          const fh = await this.opfsDir.getFileHandle(key);
          const file = await fh.getFile();
          return new Uint8Array(await file.arrayBuffer());
        } catch (e) {
          return null;
        }
      }
      if (this.mode === 'idb') {
        return new Promise((resolve) => {
          try {
            const tx = this.idb.transaction(IDB_STORE, 'readonly');
            const req = tx.objectStore(IDB_STORE).get(key);
            req.onsuccess = () => resolve(req.result ? new Uint8Array(req.result) : null);
            req.onerror = () => resolve(null);
          } catch (e) {
            resolve(null);
          }
        });
      }
      return null;
    }

    async put(key, bytes) {
      if (this.mode === 'opfs') {
        try {
          const fh = await this.opfsDir.getFileHandle(key, { create: true });
          const w = await fh.createWritable();
          await w.write(bytes);
          await w.close();
        } catch (e) {
          // Ignore quota errors; RAM cache still serves current session
        }
        return;
      }
      if (this.mode === 'idb') {
        try {
          const tx = this.idb.transaction(IDB_STORE, 'readwrite');
          tx.objectStore(IDB_STORE).put(bytes, key);
        } catch (e) {}
      }
    }
  }

  class SaWebFS {
    constructor(assetsBaseUrl) {
      this.assetsBaseUrl = assetsBaseUrl.replace(/\/+$/, '');
      this.entries = [];        // [{ id, key, rel, hash, size }]
      this.byKey = new Map();   // lowercase rel path -> entry
      this.dirSet = new Set();  // lowercase dir paths
      this.dirs = [];
      this.ram = new Map();     // chunkKey -> Uint8Array (LRU order via Map insertion order)
      this.inflight = new Map();// chunkKey -> Promise<Uint8Array>
      this.store = new PersistentChunkStore();
      this.cdPending = {};
      this.stats = {
        netBytes: 0,
        cacheBytes: 0,
        ramHits: 0,
        storeHits: 0,
        netFetches: 0,
      };
    }

    async init() {
      await this.store.init();
      const resp = await fetch(this.assetsBaseUrl + '/manifest.json');
      if (!resp.ok) {
        throw new Error('Failed to fetch manifest.json: HTTP ' + resp.status);
      }
      const manifest = await resp.json();
      let id = 0;
      for (const item of manifest.files) {
        const rel = item.p;
        const key = rel.toLowerCase();
        const entry = { id: id++, key, rel, hash: fnv1aHex(key), size: item.s };
        this.entries.push(entry);
        this.byKey.set(key, entry);
        // Record every parent directory
        let slash = key.indexOf('/');
        while (slash !== -1) {
          this.dirSet.add(key.slice(0, slash));
          slash = key.indexOf('/', slash + 1);
        }
      }
      this.dirs = Array.from(this.dirSet).sort();
      return this;
    }

    lookup(key) {
      return this.byKey.get(key.toLowerCase()) || null;
    }

    isDir(key) {
      if (!key) return true;
      return this.dirSet.has(key.toLowerCase());
    }

    _ramGet(chunkKey) {
      const data = this.ram.get(chunkKey);
      if (!data) return null;
      // Refresh LRU position
      this.ram.delete(chunkKey);
      this.ram.set(chunkKey, data);
      return data;
    }

    _ramPut(chunkKey, data) {
      if (this.ram.has(chunkKey)) this.ram.delete(chunkKey);
      this.ram.set(chunkKey, data);
      while (this.ram.size > MAX_RAM_CHUNKS) {
        const oldest = this.ram.keys().next().value;
        this.ram.delete(oldest);
      }
    }

    // Fast synchronous read when every required chunk is already resident in RAM LRU.
    // Returns bytes copied, or -2 on cache miss (caller falls back to async readRange).
    readHot(fileId, offset, len, dstPtr) {
      const entry = this.entries[fileId];
      if (!entry) return -1;
      if (offset >= entry.size || len === 0) return 0;
      const clamped = Math.min(len, entry.size - offset);
      const firstChunk = Math.floor(offset / CHUNK_SIZE);
      const lastChunk = Math.floor((offset + clamped - 1) / CHUNK_SIZE);
      const chunks = [];
      for (let c = firstChunk; c <= lastChunk; c++) {
        const ck = entry.hash + '_' + c;
        const data = this._ramGet(ck);
        if (!data) return -2;
        chunks.push(data);
      }
      const heap = root.Module.HEAPU8;
      let written = 0;
      for (let c = firstChunk; c <= lastChunk; c++) {
        const data = chunks[c - firstChunk];
        const chunkOff = c === firstChunk ? offset - c * CHUNK_SIZE : 0;
        const take = Math.min(clamped - written, data.byteLength - chunkOff);
        heap.set(data.subarray(chunkOff, chunkOff + take), dstPtr + written);
        written += take;
      }
      this.stats.ramHits++;
      return written;
    }

    async _loadChunk(entry, chunkIdx) {
      const ck = entry.hash + '_' + chunkIdx;
      const inRam = this._ramGet(ck);
      if (inRam) {
        this.stats.ramHits++;
        return inRam;
      }
      if (this.inflight.has(ck)) {
        return this.inflight.get(ck);
      }
      const promise = (async () => {
        const fromStore = await this.store.get(ck);
        if (fromStore) {
          this.stats.storeHits++;
          this.stats.cacheBytes += fromStore.byteLength;
          this._ramPut(ck, fromStore);
          return fromStore;
        }
        const start = chunkIdx * CHUNK_SIZE;
        const end = Math.min(entry.size - 1, start + CHUNK_SIZE - 1);
        const url = this.assetsBaseUrl + '/' + entry.rel.split('/').map(encodeURIComponent).join('/');
        const headers = entry.size <= CHUNK_SIZE ? {} : { Range: 'bytes=' + start + '-' + end };
        const resp = await fetch(url, { headers });
        if (!resp.ok && resp.status !== 206) {
          throw new Error('Range fetch failed ' + resp.status + ' for ' + entry.rel);
        }
        let bytes = new Uint8Array(await resp.arrayBuffer());
        // Handle servers that ignore Range on small files or return whole body
        if (resp.status === 200 && entry.size > CHUNK_SIZE && bytes.byteLength === entry.size) {
          bytes = bytes.slice(start, end + 1);
        }
        this.stats.netFetches++;
        this.stats.netBytes += bytes.byteLength;
        this._ramPut(ck, bytes);
        // Persist asynchronously so we never stall the frame on OPFS disk flush
        this.store.put(ck, bytes);
        return bytes;
      })();
      this.inflight.set(ck, promise);
      try {
        return await promise;
      } finally {
        this.inflight.delete(ck);
      }
    }

    async readRange(fileId, offset, len, dstPtr) {
      const entry = this.entries[fileId];
      if (!entry) return -1;
      if (offset >= entry.size || len === 0) return 0;
      const clamped = Math.min(len, entry.size - offset);
      const firstChunk = Math.floor(offset / CHUNK_SIZE);
      const lastChunk = Math.floor((offset + clamped - 1) / CHUNK_SIZE);
      const jobs = [];
      for (let c = firstChunk; c <= lastChunk; c++) {
        jobs.push(this._loadChunk(entry, c));
      }
      const chunks = await Promise.all(jobs);
      const heap = root.Module.HEAPU8;
      let written = 0;
      for (let c = firstChunk; c <= lastChunk; c++) {
        const data = chunks[c - firstChunk];
        const chunkOff = c === firstChunk ? offset - c * CHUNK_SIZE : 0;
        const take = Math.min(clamped - written, data.byteLength - chunkOff);
        heap.set(data.subarray(chunkOff, chunkOff + take), dstPtr + written);
        written += take;
      }
      return written;
    }
  }

  root.SaWebFS = SaWebFS;
})(globalThis);
