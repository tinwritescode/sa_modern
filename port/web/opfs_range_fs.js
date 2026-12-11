// 3-tier persistent HTTP Range virtual filesystem for sa_modern WebAssembly:
// RAM LRU -> OPFS -> Cache Storage API -> IndexedDB -> HTTP Range / CDN.
// Streams large GTA:SA archives (gta3.img, gta_int.img, audio/sfx/*) in 256 KB aligned chunks
// instead of preloading gigabytes into browser RAM. Works on Chrome and Safari.
(function (root) {
  'use strict';

  const CHUNK_SIZE = 256 * 1024; // 256 KB aligned blocks
  const MAX_RAM_CHUNKS = 256;    // ~64 MB hot LRU in JS RAM
  const CACHE_DIR = 'sa_modern_v024_chunks';
  const CACHE_API_NAME = 'sa_modern_assets_v1';
  const IDB_NAME = 'sa_modern_v024_cache';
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
      this.cacheApi = null;
      this.idb = null;
    }

    async init() {
      // Open Browser Cache Storage API in parallel as secondary/primary CDN chunk cache
      try {
        if (typeof caches !== 'undefined' && typeof caches.open === 'function') {
          this.cacheApi = await caches.open(CACHE_API_NAME);
        }
      } catch (e) {
        this.cacheApi = null;
      }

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
            this.mode = this.cacheApi ? 'opfs+cache' : 'opfs';
            return;
          }
        }
      } catch (e) {
        // Fall through to Cache Storage / IndexedDB
      }

      if (this.cacheApi) {
        this.mode = 'cache-storage';
        return;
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

    _cacheUrl(key) {
      return 'https://sa-modern-chunk.local/' + encodeURIComponent(key);
    }

    async get(key) {
      if (this.opfsDir) {
        try {
          const fh = await this.opfsDir.getFileHandle(key);
          const file = await fh.getFile();
          return new Uint8Array(await file.arrayBuffer());
        } catch (e) {
          // miss in OPFS, check Cache Storage fallback
        }
      }
      if (this.cacheApi) {
        try {
          const match = await this.cacheApi.match(this._cacheUrl(key));
          if (match) return new Uint8Array(await match.arrayBuffer());
        } catch (e) {}
      }
      if (this.idb) {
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
      if (this.opfsDir) {
        try {
          const fh = await this.opfsDir.getFileHandle(key, { create: true });
          const w = await fh.createWritable();
          await w.write(bytes);
          await w.close();
          return;
        } catch (e) {}
      }
      if (this.cacheApi) {
        try {
          const resp = new Response(bytes, {
            headers: {
              'Content-Type': 'application/octet-stream',
              'Cache-Control': 'public, max-age=31536000, immutable',
            },
          });
          await this.cacheApi.put(this._cacheUrl(key), resp);
          return;
        } catch (e) {}
      }
      if (this.idb) {
        try {
          const tx = this.idb.transaction(IDB_STORE, 'readwrite');
          tx.objectStore(IDB_STORE).put(bytes, key);
        } catch (e) {}
      }
    }
  }

  class SaWebFS {
    constructor(assetsBaseUrl, opts) {
      this.assetsBaseUrl = assetsBaseUrl.replace(/\/+$/, '');
      this.cdnBaseUrl = (opts && opts.cdnOrigin) ? opts.cdnOrigin.replace(/\/+$/, '') : '';
      this.manifestVersion = 'v1';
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
      const manifestUrl = (this.cdnBaseUrl || this.assetsBaseUrl) + '/manifest.json';
      const resp = await fetch(manifestUrl);
      if (!resp.ok) {
        throw new Error('Failed to fetch manifest.json: HTTP ' + resp.status);
      }
      const manifest = await resp.json();
      if (manifest.version) this.manifestVersion = String(manifest.version);
      if (!this.cdnBaseUrl && manifest.cdnOrigin) {
        this.cdnBaseUrl = String(manifest.cdnOrigin).replace(/\/+$/, '');
      }
      let id = 0;
      for (const item of manifest.files) {
        const rel = item.p;
        const key = rel.toLowerCase();
        const fileHash = item.h || fnv1aHex(this.manifestVersion + ':' + key);
        const entry = { id: id++, key, rel, hash: fileHash, size: item.s };
        this.entries.push(entry);
        this.byKey.set(key, entry);
        let slash = key.indexOf('/');
        while (slash !== -1) {
          this.dirSet.add(key.slice(0, slash));
          slash = key.indexOf('/', slash + 1);
        }
      }
      this.dirs = Array.from(this.dirSet).sort();
      return this;
    }

    // Device-aware background prefetch of small startup files (2 concurrent on touch, 8 on desktop)
    async prefetchStartup(patterns) {
      const isCoarse = typeof matchMedia === 'function' && matchMedia('(pointer: coarse)').matches;
      const concurrency = isCoarse ? 2 : 8;
      const targets = [];
      for (const e of this.entries) {
        if (e.size > 0 && e.size <= CHUNK_SIZE && patterns.some((p) => e.key.endsWith(p))) {
          targets.push(e);
        }
      }
      let idx = 0;
      const worker = async () => {
        while (idx < targets.length) {
          const entry = targets[idx++];
          try { await this._loadChunk(entry, 0); } catch (e) {}
        }
      };
      const jobs = [];
      for (let i = 0; i < Math.min(concurrency, targets.length); i++) jobs.push(worker());
      await Promise.all(jobs);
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
        const base = this.cdnBaseUrl || this.assetsBaseUrl;
        const url = base + '/' + entry.rel.split('/').map(encodeURIComponent).join('/');
        const headers = entry.size <= CHUNK_SIZE ? {} : { Range: 'bytes=' + start + '-' + end };
        const resp = await fetch(url, { headers });
        if (!resp.ok && resp.status !== 206) {
          throw new Error('Range fetch failed ' + resp.status + ' for ' + entry.rel);
        }
        let bytes = new Uint8Array(await resp.arrayBuffer());
        if (resp.status === 200 && entry.size > CHUNK_SIZE && bytes.byteLength === entry.size) {
          bytes = bytes.slice(start, end + 1);
        }
        this.stats.netFetches++;
        this.stats.netBytes += bytes.byteLength;
        this._ramPut(ck, bytes);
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
