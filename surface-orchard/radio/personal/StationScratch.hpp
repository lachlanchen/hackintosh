// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#if defined(KERNEL)
#include <IOKit/IOLib.h>
#elif defined(ORCHARD_SCRATCH_TEST)
#include <stddef.h>
void *IOMalloc(size_t);
void IOFree(void *,size_t);
#elif defined(ORCHARD_SCRATCH_HOST)
#include <stdlib.h>
#else
#error "Unexpected firmware scratch build"
#endif

// CPU staging only. The upload device owns a separate DMA buffer.
template<unsigned bytes> class OrchardUploadBlock final {
    unsigned char *storage;
public:
#if !defined(KERNEL) && defined(ORCHARD_SCRATCH_HOST)
    OrchardUploadBlock():storage(static_cast<unsigned char *>(malloc(bytes))) {}
#else
    OrchardUploadBlock():storage(static_cast<unsigned char *>(IOMalloc(bytes))) {}
#endif
    OrchardUploadBlock(const OrchardUploadBlock &)=delete;
    OrchardUploadBlock &operator=(const OrchardUploadBlock &)=delete;
    unsigned char *get() const { return storage; }
    ~OrchardUploadBlock() {
        if (storage) {
            __builtin_memset(storage,0,bytes);
#if !defined(KERNEL) && defined(ORCHARD_SCRATCH_HOST)
            free(storage);
#else
            IOFree(storage,bytes);
#endif
        }
    }
};

// The connection lock keeps the FIND_BSS result stable until BSS_START.
// Clear the rest of the union, including unused variants and padding.
template<class Request> inline void orchardResetBss(Request &request,bool start) {
    constexpr size_t first=__builtin_offsetof(Request,param.ssid_bssid);
    constexpr size_t last=first+sizeof(request.param.ssid_bssid);
    static_assert(first>0 && last<=sizeof(Request));
    auto bytes=reinterpret_cast<unsigned char *>(&request);
    if (!start) {
        __builtin_memset(bytes,0,sizeof(Request));
        return;
    }
    __builtin_memset(bytes,0,first);
    __builtin_memset(bytes+last,0,sizeof(Request)-last);
}
