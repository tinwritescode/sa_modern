// Virtual read-only game asset layer for the Emscripten web port.
// Backed by port/web/opfs_range_fs.js (256 KB HTTP Range blocks cached in OPFS/IndexedDB + RAM LRU).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// Lookup a game asset path (relative to /game or prefixed with /game/).
// Case-insensitive, accepts Windows backslashes. Returns fileId >= 0 and sets *sizeOut, or -1 if not found.
int WebFsLookup(const char *path, uint64_t *sizeOut);

// True if path resolves to a directory inside the game asset manifest.
int WebFsIsDir(const char *path);

// Read [offset, offset + len) from fileId into dst (suspends via Asyncify if chunk not in RAM).
// Returns bytes read, or -1 on error.
int WebFsRead(int fileId, uint64_t offset, void *dst, size_t len);

// Open a read-only FILE* via fopencookie backed by WebFsRead (handles CR LF stripping when textMode != 0).
FILE *WebFsOpenFile(int fileId, uint64_t size, int textMode);

// Create empty directory entries in Emscripten MEMFS for every directory in the game manifest
// so native chdir/getcwd work unchanged.
void WebFsPopulateDirs(void);

#ifdef __cplusplus
}
#endif
