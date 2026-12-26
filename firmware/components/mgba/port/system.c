// What mGBA asks of the system, and the parts of it that are left out.
//
// This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed with this file,
// You can obtain one at http://mozilla.org/MPL/2.0/.
#include <esp_heap_caps.h>
#include <string.h>
#include <stdlib.h>
void* anonymousMemoryMap(size_t n) {
    void* p = heap_caps_calloc(1, n, n <= 40 * 1024 ? MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT : MALLOC_CAP_SPIRAM);
    return p ? p : heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM);
}
void mappedMemoryFree(void* p, size_t n) { free(p); }

// Programs that are written while the card runs (upstream/src/arm/translate.c). They lie in the memory outside; the bus for data and the bus for
// instructions see the same memory 96 MB apart, through a cache each.
#ifdef __XTENSA__
#include <esp_cache.h>
#include <stddef.h>
#define APART 0x06000000
#define LINE 64
void* TranslateMemory(size_t n) { return heap_caps_aligned_calloc(LINE, 1, (n + LINE - 1) & -LINE, MALLOC_CAP_SPIRAM); }
void TranslateGive(void* p) { heap_caps_free(p); }
ptrdiff_t TranslateReady(void* p, size_t n) {
    const uintptr_t from = (uintptr_t) p & -LINE, to = ((uintptr_t) p + n + LINE - 1) & -LINE;
    esp_cache_msync((void*) from, to - from, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
    esp_cache_msync((void*) (from + APART), to - from, ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_INST);
    __asm__ volatile("isync");
    return APART;
}
#endif

#define NONE(x) void* x(void) { return 0; }
NONE(GBAVideoProxyRendererCreate) NONE(GBAVideoProxyRendererShim) NONE(GBAVideoProxyRendererUnshim) NONE(GBVideoProxyRendererCreate)
NONE(GBVideoProxyRendererShim) NONE(GBVideoProxyRendererUnshim) NONE(mVideoLogContextCreate) NONE(mVideoLogContextDestroy) NONE(mVideoLogContextInitialState)
NONE(mVideoLogContextLoad) NONE(mVideoLogContextRewind) NONE(mVideoLogCoreFind) NONE(mVideoLoggerAddChannel) NONE(mVideoLoggerAttachChannel)
NONE(mVideoLoggerRendererCreate) NONE(mVideoLoggerRendererRun) NONE(mVideoThreadProxyCreate)

#include <mgba/core/version.h>
MGBA_EXPORT const char* const gitCommit = "40d1a94731b08aecf6626a2159aca21f0871985a-anetcard";
MGBA_EXPORT const char* const gitCommitShort = "40d1a94-anetcard";
MGBA_EXPORT const char* const gitBranch = "master";
MGBA_EXPORT const int gitRevision = 1;
MGBA_EXPORT const char* const binaryName = "mgba";
MGBA_EXPORT const char* const projectName = "mGBA";
MGBA_EXPORT const char* const projectVersion = "0.12-1-40d1a94-anetcard";

