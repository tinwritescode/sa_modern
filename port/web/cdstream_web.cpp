// Web CD stream (IOP/cdstream/CdStream.h) backed by the OPFS + HTTP Range loader (port/web/opfs_range_fs.js).
// Replaces port/linux/platform/cdstream_linux.cpp without pthreads:
// - CdStreamRead dispatches an asynchronous JS Range/OPFS fetch immediately (allowing concurrent prefetching).
// - CdStreamGetStatus polls whether the JS Promise finished.
// - CdStreamSync awaits the pending channel via Asyncify if not yet complete.
#include "../linux/platform/platform.h"
#include "web_fs.h"

#include "IOP/cdstream/CdStream.h"

#include <emscripten.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CDSTREAM_SECTOR_SIZE 2048
#define CDSTREAM_IMAGE_SHIFT 24
#define CDSTREAM_SECTOR_MASK 0xffffff

char gCdImageNames[MAX_CDIMAGES][64];

namespace {

struct WebChannel {
    int state;  // 0 = idle, 1 = reading, 2 = error
    int error;
    int polls;
    double lastPollMs;
};

int imageFileIds[MAX_CDIMAGES];
uint64_t imageSizes[MAX_CDIMAGES];
int numChannels;
WebChannel *channels;
int lastPosnRead;

EM_JS(void, js_cd_start_read, (int cid, int fileId, uint32_t offLo, uint32_t offHi, uint32_t bytes, uint32_t dstPtr, uint32_t statePtr), {
    if (!globalThis.__saWebFS) {
        HEAP32[statePtr >> 2] = 2;
        return;
    }
    var offset = offLo + offHi * 4294967296;
    // Fast synchronous completion if every chunk is already in RAM LRU
    var hot = globalThis.__saWebFS.readHot(fileId, offset, bytes, dstPtr);
    if (hot >= 0) {
        HEAP32[statePtr >> 2] = 0;
        return;
    }
    var p = globalThis.__saWebFS.readRange(fileId, offset, bytes, dstPtr).then(function(got) {
        HEAP32[statePtr >> 2] = got >= 0 ? 0 : 2;
        if (globalThis.__saWebFS.cdPending) delete globalThis.__saWebFS.cdPending[cid];
    }, function() {
        HEAP32[statePtr >> 2] = 2;
        if (globalThis.__saWebFS.cdPending) delete globalThis.__saWebFS.cdPending[cid];
    });
    if (!globalThis.__saWebFS.cdPending) globalThis.__saWebFS.cdPending = {};
    globalThis.__saWebFS.cdPending[cid] = p;
});

EM_ASYNC_JS(void, js_cd_wait, (int cid), {
    if (globalThis.__saWebFS && globalThis.__saWebFS.cdPending && globalThis.__saWebFS.cdPending[cid]) {
        await globalThis.__saWebFS.cdPending[cid];
    }
});

}  // namespace

int32 GetGTA3ImgSize()
{
    if (imageFileIds[0] < 0)
        return 0;
    return (int32)imageSizes[0];
}

void CdStreamInit(int count)
{
    for (int i = 0; i < MAX_CDIMAGES; i++) {
        imageFileIds[i] = -1;
        imageSizes[i] = 0;
        gCdImageNames[i][0] = '\0';
    }
    numChannels = count;
    channels = new WebChannel[count];
    memset(channels, 0, sizeof(WebChannel) * count);
}

void CdStreamShutdown()
{
    delete[] channels;
    channels = NULL;
    numChannels = 0;
}

int CdStreamOpen(const char *pFilename, bool)
{
    int i;
    for (i = 0; i < MAX_CDIMAGES; i++)
        if (imageFileIds[i] < 0)
            break;
    if (i == MAX_CDIMAGES)
        return 0;
    uint64_t size = 0;
    int id = WebFsLookup(pFilename, &size);
    if (id < 0)
        return 0;
    imageFileIds[i] = id;
    imageSizes[i] = size;
    strncpy(gCdImageNames[i], pFilename, sizeof(gCdImageNames[i]) - 1);
    gCdImageNames[i][sizeof(gCdImageNames[i]) - 1] = '\0';
    return i << CDSTREAM_IMAGE_SHIFT;
}

int CdStreamRead(int cid, void *pBuffer, unsigned int posn, unsigned int size)
{
    lastPosnRead = posn + size;
    int image = posn >> CDSTREAM_IMAGE_SHIFT;
    if (image < 0 || image >= MAX_CDIMAGES || imageFileIds[image] < 0)
        return 0;
    WebChannel &ch = channels[cid];
    if (ch.state == 1)
        return 0;
    ch.state = 1;
    ch.error = 0;
    ch.polls = 0;
    ch.lastPollMs = 0.0;
    uint64_t offset = (uint64_t)(posn & CDSTREAM_SECTOR_MASK) * CDSTREAM_SECTOR_SIZE;
    uint32_t bytes = size * CDSTREAM_SECTOR_SIZE;
    if (portRateTrace) {
        portRateCdReads++;
        portRateCdBytes += bytes;
    }
    js_cd_start_read(cid, imageFileIds[image], (uint32_t)(offset & 0xffffffffu), (uint32_t)(offset >> 32), bytes,
                     (uint32_t)(uintptr_t)pBuffer, (uint32_t)(uintptr_t)&ch.state);
    return 1;
}

int CdStreamGetStatus(int cid)
{
    WebChannel &ch = channels[cid];
    if (ch.state == 1) {
        double now = emscripten_get_now();
        // Tight spin-wait loops (e.g. CAudioEngine::InitialisePostLoading, CStreaming::RetryLoadFile)
        // poll CdStreamGetStatus back-to-back without yielding to the browser event loop.
        // Detect tight polls (< 8 ms apart) and await the pending OPFS/Range Promise immediately,
        // while leaving normal per-frame (~16 ms) gameplay polling non-blocking.
        if (ch.polls > 0 && (now - ch.lastPollMs) < 8.0) {
            js_cd_wait(cid);
        } else {
            ch.polls = 1;
            ch.lastPollMs = now;
        }
    }
    if (ch.state == 1)
        return CDSTREAM_STATUS_READING;
    ch.polls = 0;
    if (ch.state == 2) {
        ch.state = 0;
        return CDSTREAM_STATUS_READ_ERROR;
    }
    return 0;
}

int CdStreamGetLastPosn() { return lastPosnRead; }

int CdStreamSync(int cid)
{
    WebChannel &ch = channels[cid];
    while (ch.state == 1)
        js_cd_wait(cid);
    if (ch.state == 2) {
        ch.state = 0;
        return CDSTREAM_STATUS_READ_ERROR;
    }
    return 0;
}

void CdStreamRemoveImages()
{
    for (int i = 0; i < numChannels; i++)
        CdStreamSync(i);
    for (int i = 0; i < MAX_CDIMAGES; i++) {
        imageFileIds[i] = -1;
        imageSizes[i] = 0;
        gCdImageNames[i][0] = '\0';
    }
}
