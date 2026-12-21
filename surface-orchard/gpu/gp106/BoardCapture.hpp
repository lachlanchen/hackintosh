// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::pascal::frame {
// Only metadata already observed on this Surface. This is a diagnostic
// comparison, never an authorization to initialize the card.
template<class Sizing>
inline bool captureMatch(uint32_t bytes,const char *reason,uint32_t evidence,const Sizing &s) {
    constexpr uint32_t blocks=(63u<<16)|89u,pre=1u<<25;
    return bytes==0x90000 && reason && !__builtin_strcmp(reason,"extension-version-match") &&
           evidence==0x1b909cu && s.product==0x1c00 && s.infoDevice==0x10000 &&
           (s.shape&~(pre|0xf0u))==0x10000006u && s.init==blocks &&
           (s.shape&pre ? s.combined==blocks : !s.combined);
}

// The caller holds a reference across publish. Only the thread which
// removes 'ready' owns the extra reference, including on invalidation.
// The caller identity is compared, never dereferenced.
template<class Buffer> class CapturedBoard final {
    enum : unsigned { empty, writing, ready, closed };
    unsigned state=empty;
    Buffer *image=nullptr;
    const void *owner=nullptr;
    int pid=0;
    uint64_t issued=0;
    bool transition(unsigned from,unsigned to) {
        return __atomic_compare_exchange_n(&state,&from,to,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
public:
    CapturedBoard()=default;
    CapturedBoard(const CapturedBoard &)=delete;
    CapturedBoard &operator=(const CapturedBoard &)=delete;

    bool publish(Buffer *value,const void *task,int process,uint64_t now) {
        if (!value || !task || process<=0 || !now || !transition(empty,writing)) return false;
        value->retain();
        owner=task;
        pid=process;
        issued=now;
        image=value;
        if (transition(writing,ready)) return true;
        value->release();
        return false;
    }
    void cancel() {
        if (__atomic_exchange_n(&state,closed,__ATOMIC_ACQ_REL)==ready) image->release();
    }
    Buffer *take(bool privileged,const void *task,int process,uint64_t now) {
        if (!privileged || __atomic_load_n(&state,__ATOMIC_ACQUIRE)!=ready) return nullptr;
        if (now<issued || now-issued>=10000000000ULL) {
            cancel();
            return nullptr;
        }
        if (owner!=task || pid!=process || !transition(ready,closed)) return nullptr;
        return image;
    }
};
}
