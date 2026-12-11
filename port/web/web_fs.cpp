// C++ <-> JS bridge for the OPFS + HTTP Range virtual filesystem (port/web/opfs_range_fs.js).
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "web_fs.h"

#include <emscripten.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

namespace {

// Normalize a path (either relative to current working directory or absolute under /game)
// into a lowercase relative manifest key (e.g. "models/gta3.img"). Returns empty string if outside /game.
std::string NormalizeGameKey(const char *rawPath)
{
    if (!rawPath || !*rawPath)
        return std::string();

    std::string p(rawPath);
    for (size_t i = 0; i < p.size(); i++)
        if (p[i] == '\\')
            p[i] = '/';

    // Strip trailing spaces/dots on components as Win32 does (matches win32.cpp ResolvePath)
    std::string full;
    if (p[0] == '/') {
        full = p;
    } else {
        char cwd[1024];
        if (!getcwd(cwd, sizeof(cwd)))
            cwd[0] = '\0';
        full = std::string(cwd) + "/" + p;
    }

    // Collapse "." and ".." segments
    std::string parts[64];
    int depth = 0;
    size_t i = 0;
    while (i < full.size()) {
        while (i < full.size() && full[i] == '/')
            i++;
        if (i >= full.size())
            break;
        size_t j = full.find('/', i);
        if (j == std::string::npos)
            j = full.size();
        std::string seg = full.substr(i, j - i);
        if (seg != "." && seg != "..") {
            while (!seg.empty() && (seg[seg.size() - 1] == ' ' || seg[seg.size() - 1] == '.'))
                seg.erase(seg.size() - 1);
        }
        if (seg == "..") {
            if (depth > 0)
                depth--;
        } else if (!seg.empty() && seg != ".") {
            if (depth < 64)
                parts[depth++] = seg;
        }
        i = j;
    }

    if (depth == 0)
        return std::string();
    // Must reside under /game
    std::string root = parts[0];
    for (size_t k = 0; k < root.size(); k++)
        if (root[k] >= 'A' && root[k] <= 'Z')
            root[k] = (char)(root[k] - 'A' + 'a');
    if (root != "game")
        return std::string();

    std::string rel;
    for (int d = 1; d < depth; d++) {
        if (d > 1)
            rel += '/';
        for (size_t k = 0; k < parts[d].size(); k++) {
            char c = parts[d][k];
            if (c >= 'A' && c <= 'Z')
                c = (char)(c - 'A' + 'a');
            rel += c;
        }
    }
    return rel;
}

EM_JS(int, js_webfs_lookup, (const char *keyPtr, uint32_t *sizeLoOut, uint32_t *sizeHiOut), {
    if (!globalThis.__saWebFS) return -1;
    var key = UTF8ToString(keyPtr);
    var entry = globalThis.__saWebFS.lookup(key);
    if (!entry) return -1;
    if (sizeLoOut) HEAPU32[sizeLoOut >> 2] = entry.size >>> 0;
    if (sizeHiOut) HEAPU32[sizeHiOut >> 2] = Math.floor(entry.size / 4294967296) >>> 0;
    return entry.id;
});

EM_JS(int, js_webfs_is_dir, (const char *keyPtr), {
    if (!globalThis.__saWebFS) return 0;
    return globalThis.__saWebFS.isDir(UTF8ToString(keyPtr)) ? 1 : 0;
});

EM_JS(void, js_webfs_populate_dirs, (), {
    if (!globalThis.__saWebFS) return;
    var dirs = globalThis.__saWebFS.dirs;
    try { FS.mkdir('/game'); } catch (e) {}
    for (var i = 0; i < dirs.length; i++) {
        var parts = dirs[i].split('/');
        var cur = '/game';
        for (var j = 0; j < parts.length; j++) {
            if (!parts[j]) continue;
            cur += '/' + parts[j];
            try { FS.mkdir(cur); } catch (e) {}
        }
    }
});

// Fast path when all chunks are already in RAM LRU (zero Asyncify suspend!)
EM_JS(int, js_webfs_read_hot, (int fileId, uint32_t offLo, uint32_t offHi, uint32_t len, uint32_t dstPtr), {
    if (!globalThis.__saWebFS) return -2;
    var offset = offLo + offHi * 4294967296;
    return globalThis.__saWebFS.readHot(fileId, offset, len, dstPtr);
});

// Async path when one or more 256 KB chunks need OPFS or HTTP Range fetch
EM_ASYNC_JS(int, js_webfs_read_async, (int fileId, uint32_t offLo, uint32_t offHi, uint32_t len, uint32_t dstPtr), {
    if (!globalThis.__saWebFS) return -1;
    var offset = offLo + offHi * 4294967296;
    return await globalThis.__saWebFS.readRange(fileId, offset, len, dstPtr);
});

struct WebCookieFile {
    int fileId;
    uint64_t size;
    uint64_t pos;
    int textMode;
    // Small read-ahead buffer (64 KB) so fgetc/fgets doesn't cross C->JS boundary per byte
    unsigned char buf[65536];
    uint64_t bufStart;
    size_t bufLen;
};

int RefillCookieBuffer(WebCookieFile *f)
{
    if (f->pos >= f->size) {
        f->bufStart = f->pos;
        f->bufLen = 0;
        return 0;
    }
    uint64_t avail = f->size - f->pos;
    size_t want = avail < sizeof(f->buf) ? (size_t)avail : sizeof(f->buf);
    int got = WebFsRead(f->fileId, f->pos, f->buf, want);
    if (got <= 0) {
        f->bufStart = f->pos;
        f->bufLen = 0;
        return got;
    }
    f->bufStart = f->pos;
    f->bufLen = (size_t)got;
    return got;
}

ssize_t WebCookieRead(void *cookie, char *out, size_t size)
{
    WebCookieFile *f = (WebCookieFile *)cookie;
    if (f->pos >= f->size || size == 0)
        return 0;

    if (!f->textMode) {
        // Large binary reads bypass the 64 KB buffer directly into caller's buffer
        if (size >= sizeof(f->buf)) {
            uint64_t avail = f->size - f->pos;
            size_t want = size < avail ? size : (size_t)avail;
            int got = WebFsRead(f->fileId, f->pos, out, want);
            if (got < 0)
                return -1;
            f->pos += (uint64_t)got;
            return (ssize_t)got;
        }
        size_t copied = 0;
        while (copied < size && f->pos < f->size) {
            if (f->pos < f->bufStart || f->pos >= f->bufStart + f->bufLen) {
                int r = RefillCookieBuffer(f);
                if (r <= 0)
                    break;
            }
            size_t off = (size_t)(f->pos - f->bufStart);
            size_t avail = f->bufLen - off;
            size_t take = (size - copied) < avail ? (size - copied) : avail;
            memcpy(out + copied, f->buf + off, take);
            f->pos += take;
            copied += take;
        }
        return (ssize_t)copied;
    }

    // Text mode: strip CR before LF (matches win32.cpp TextRead)
    size_t written = 0;
    while (written < size && f->pos < f->size) {
        if (f->pos < f->bufStart || f->pos >= f->bufStart + f->bufLen) {
            int r = RefillCookieBuffer(f);
            if (r <= 0)
                break;
        }
        unsigned char c = f->buf[(size_t)(f->pos - f->bufStart)];
        f->pos++;
        if (c == '\r' && f->pos < f->size) {
            if (f->pos < f->bufStart || f->pos >= f->bufStart + f->bufLen)
                RefillCookieBuffer(f);
            if (f->pos >= f->bufStart && f->pos < f->bufStart + f->bufLen &&
                f->buf[(size_t)(f->pos - f->bufStart)] == '\n') {
                f->pos++;
                c = '\n';
            }
        }
        out[written++] = (char)c;
        if (c == '\n')
            break;
    }
    return (ssize_t)written;
}

int WebCookieSeek(void *cookie, off64_t *position, int whence)
{
    WebCookieFile *f = (WebCookieFile *)cookie;
    int64_t target = 0;
    if (whence == SEEK_SET)
        target = (int64_t)*position;
    else if (whence == SEEK_CUR)
        target = (int64_t)f->pos + (int64_t)*position;
    else if (whence == SEEK_END)
        target = (int64_t)f->size + (int64_t)*position;
    else
        return -1;
    if (target < 0)
        return -1;
    f->pos = (uint64_t)target;
    *position = (off64_t)f->pos;
    return 0;
}

int WebCookieClose(void *cookie)
{
    delete (WebCookieFile *)cookie;
    return 0;
}

}  // namespace

extern "C" {

int WebFsLookup(const char *path, uint64_t *sizeOut)
{
    std::string key = NormalizeGameKey(path);
    if (key.empty())
        return -1;
    uint32_t lo = 0, hi = 0;
    int id = js_webfs_lookup(key.c_str(), &lo, &hi);
    if (id >= 0 && sizeOut)
        *sizeOut = ((uint64_t)hi << 32) | (uint64_t)lo;
    return id;
}

int WebFsIsDir(const char *path)
{
    std::string key = NormalizeGameKey(path);
    if (key.empty())
        return 0;
    return js_webfs_is_dir(key.c_str());
}

int WebFsRead(int fileId, uint64_t offset, void *dst, size_t len)
{
    if (fileId < 0 || !dst || len == 0)
        return 0;
    uint32_t lo = (uint32_t)(offset & 0xffffffffu);
    uint32_t hi = (uint32_t)(offset >> 32);
    int hot = js_webfs_read_hot(fileId, lo, hi, (uint32_t)len, (uint32_t)(uintptr_t)dst);
    if (hot >= 0)
        return hot;
    return js_webfs_read_async(fileId, lo, hi, (uint32_t)len, (uint32_t)(uintptr_t)dst);
}

FILE *WebFsOpenFile(int fileId, uint64_t size, int textMode)
{
    WebCookieFile *f = new WebCookieFile();
    f->fileId = fileId;
    f->size = size;
    f->pos = 0;
    f->textMode = textMode;
    f->bufStart = 0;
    f->bufLen = 0;
    cookie_io_functions_t funcs = {WebCookieRead, NULL, WebCookieSeek, WebCookieClose};
    FILE *fp = fopencookie(f, "r", funcs);
    if (!fp) {
        delete f;
        return NULL;
    }
    return fp;
}

void WebFsPopulateDirs(void)
{
    js_webfs_populate_dirs();
}

}  // extern "C"
