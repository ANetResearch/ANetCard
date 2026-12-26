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

