// SPDX-License-Identifier: MIT
// Included only by the isolated card object. The first FECS address space
// has a VRAM PDB. The later training queue uses a different, host PDB.
namespace firstContext {
namespace pr=channel::pramin;
constexpr size_t prefix=gr::fecs::reserved;
constexpr uint32_t current=0xb00, pointer=0x210;
static_assert(prefix==0x80000 && page==4096);

template<class T> void release(T *&p,size_t size) {
    if (!p) return;
    __builtin_memset(p,0,size);
    IOFree(p,size);
    p=nullptr;
}
}

void CardOwner::InstanceStore::clear() {
    firstContext::release(image,bytes);
    firstContext::release(scratch,bytes);
    firstContext::release(second,sizeof(*second));
    firstContext::release(first,sizeof(*first));
    *this={};
}

class CardOwner::InstanceIO final {
    CardOwner &card;
    const Hold &hold;
    InstanceStore &s;
    const Pass pass;
    uint64_t start=0,barrierStart=0;
    uint32_t selected=0,context=0;
    bool began=false;

    bool fixed() const {
        const auto i=channel::fifo::slot(card.pins_.grant.channel)%page/4;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        auto *slots=card.maps_[slot].view.words;
        const bool good=card.maps_[selector].view.words[firstContext::pr::selector%page/4]==selected &&
            !slots[i] && channel::fifo::channelState(slots[i+1],false) &&
            card.maps_[fe].view.words[firstContext::current/4]==context;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return good;
    }
    bool check() {
        firmware::sec2boot::Stamp stamp{};
        if (s.pass!=pass || !card.servicing_ || card.apertureReady_ ||
            card.unit_!=Unit::sec2 || !card.same(hold) ||
            !card.range(fe,count) || !card.held(hold,nullptr,stamp) ||
            s.pass!=pass || !card.range(fe,count) || !fixed() || stamp.us<s.last ||
            (began && stamp.us-start>=gr::fecs::Session::timeoutUs)) return false;
        if (!began) { began=true; start=stamp.us; }
        s.last=stamp.us;
        return true;
    }

    bool flush(UploadSync action) {
        if (!check()) return false;
        barrierStart=s.last;
        if (action==UploadSync::invalidate) {
            const uint32_t local=barrier::localDirectory(s.root);
            return !selected && local && barrier::ready(*this) &&
                write(barrier::pdb,local) && write(barrier::command,barrier::allVA) &&
                barrier::ready(*this) && active();
        }
        return barrier::complete(*this,action,s.root) && active();
    }

    bool select(uint32_t target) {
        if (selected==target) return check();
        if (!flush(UploadSync::drain) || !card.current() || !fixed()) return false;
        card.maps_[selector].view.words[firstContext::pr::selector%page/4]=target;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        selected=target;
        return check();
    }

    // Each page belongs to one range established by Arena::initial.
    // No BAR pointer survives a selector change or an ownership check.
    enum class Op { put, get, erase, compare };
    bool transfer(uint64_t address,uint8_t *bytes,size_t size,Op op) {
        const auto end=s.root+s.temporary;
        if (!size || (address|size)%4 || address<s.instance || address>=end || size>end-address ||
            (!bytes && op!=Op::erase)) return false;
        while (size) {
            const size_t room=page-address%page;
            const size_t count=size<room ? size : room;
            if (!select(firstContext::pr::window(address))) return false;
            auto *p=card.maps_[data].view.words+address%firstContext::pr::span/4;
            for (size_t off=0;off<count;off+=4) {
                if (!(off%64) && (!card.current() || !fixed())) return false;
                uint32_t word=0;
                if (op==Op::get) {
                    word=p[off/4];
                    __builtin_memcpy(bytes+off,&word,4);
                } else {
                    if (bytes) __builtin_memcpy(&word,bytes+off,4);
                    if (op==Op::compare) {
                        if (word!=p[off/4]) return false;
                    } else p[off/4]=word;
                }
            }
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            if (!check()) return false;
            size-=count;
            address+=count;
            if (bytes) bytes+=count;
        }
        return true;
    }
    bool readMirror(initial::Mirror &m) {
        __builtin_memset(&m,0,sizeof(m));
        return transfer(s.instance,m.instance,page,Op::get) &&
               transfer(s.root,m.tables,s.temporary,Op::get) && select(0);
    }
    bool matches() {
        return transfer(s.instance,s.first->instance,page,Op::compare);
    }
    bool tablesMatch() {
        return transfer(s.root,s.first->tables,s.temporary,Op::compare);
    }
public:
    InstanceIO(CardOwner &owner,const Hold &h,Pass state,uint32_t ctx)
        : card(owner),hold(h),s(card.store_),pass(state),context(ctx) {}
    bool active() {
        return check() && s.last>=barrierStart && s.last-barrierStart<barrier::budgetUs;
    }
    bool pause(unsigned us) {
        if ((us!=barrier::fifoDelay && us!=barrier::flush::delayUs) || !active()) return false;
#ifdef KERNEL
        IODelay(us);
#endif
        return active();
    }
    bool read(uint32_t address,uint32_t &word) {
        const bool mmu=address==barrier::control;
        if ((!mmu && address!=barrier::fb && address!=barrier::dirty && address!=barrier::evict) ||
            !active()) return false;
        word=card.maps_[mmu ? fb : cache].view.words[address%page/4];
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return active();
    }
    bool write(uint32_t address,uint32_t word) {
        const bool mmu=address==barrier::pdb || address==barrier::command;
        if (mmu) {
            if (selected || (pass!=Pass::writing && pass!=Pass::saving) ||
                word!=(address==barrier::command ? barrier::allVA : barrier::localDirectory(s.root)))
                return false;
        } else if (word!=barrier::flush::request ||
                   (address!=barrier::fb && address!=barrier::dirty && address!=barrier::evict))
            return false;
        if (!active()) return false;
        card.maps_[mmu ? fb : cache].view.words[address%page/4]=word;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return active();
    }

    bool enter(const initial::Input &in) {
        return card.same(in.grant) && &in.arena==s.arena && &in.channel==s.channel &&
            in.binding.pointer==s.binding.pointer && in.binding.instance==s.binding.instance &&
            in.arena.initialBytes(in.grant)==s.bytes && card.provider() && check();
    }
    bool put(const initial::Input &in) {
        // Zero only the queue's own pool, list and scratch, and the dummy
        // GR buffers mapped by this first tree. Publish the instance last.
        if (!enter(in) || !initial::encode(in,*s.first) || !initial::inspect(in,*s.first) ||
            !transfer(s.instance+page,nullptr,s.scratchEnd-s.instance-page,Op::erase) ||
            !transfer(s.working,nullptr,s.length,Op::erase) ||
            !transfer(s.root,s.first->tables,s.temporary,Op::put) ||
            !select(0) || !flush(UploadSync::visibility) ||
            !transfer(s.instance,s.first->instance,page,Op::put) ||
            !select(0) || !flush(UploadSync::visibility) || !flush(UploadSync::invalidate) ||
            !readMirror(*s.second) || !initial::inspect(in,*s.second) ||
            __builtin_memcmp(s.first,s.second,sizeof(*s.first)) ||
            !flush(UploadSync::visibility) || !readMirror(*s.first) ||
            !initial::inspect(in,*s.first) || __builtin_memcmp(s.first,s.second,sizeof(*s.first)))
            return false;
        return enter(in);
    }
    bool prepare(const initial::Input &in) {
        // This header is in the first bytes of the dummy allocation, not
        // the saved context at +0x80000. Do not rewrite neighboring words.
        uint8_t on[4]={1},zero[8]{};
        return enter(in) && matches() &&
            transfer(s.base+0x1c,on,4,Op::put) && transfer(s.base+0x20,zero,4,Op::put) &&
            transfer(s.base+0x28,zero,8,Op::put) && select(0) && flush(UploadSync::visibility) &&
            transfer(s.base,s.header,sizeof(s.header),Op::get) &&
            !__builtin_memcmp(s.header+0x1c,on,4) && !__builtin_memcmp(s.header+0x20,zero,4) &&
            !__builtin_memcmp(s.header+0x28,zero,8) && tablesMatch() && select(0) && enter(in);
    }
    bool binding(const initial::Input &in,gr::fecs::Binding &out) {
        uint8_t pointer[8]{};
        if (!enter(in) || !flush(UploadSync::visibility) || !matches() || !tablesMatch() ||
            !transfer(s.instance+firstContext::pointer,pointer,8,Op::get) ||
            !select(0) || !enter(in)) return false;
        uint64_t raw=0;
        __builtin_memcpy(&raw,pointer,sizeof(raw));
        if (raw!=s.binding.pointer) return false;
        out={raw,context};
        return true;
    }
    bool capture(const initial::Input &in,uint64_t &source) {
        // FECS has completed WFI save, and GraphicsWindow has invalidated
        // the current context. Read twice across a visibility barrier.
        uint8_t zero[8]{};
        if (s.base>=s.scratchEnd || s.scratchEnd-s.base<=firstContext::prefix ||
            !s.bytes || s.bytes>s.scratchEnd-s.base-firstContext::prefix) return false;
        const uint64_t image=s.base+firstContext::prefix;
        if (!enter(in) || !flush(UploadSync::visibility) || !matches() ||
            !transfer(image,s.scratch,s.bytes,Op::get) ||
            !select(0) || !flush(UploadSync::visibility) ||
            !transfer(image,s.image,s.bytes,Op::get) ||
            __builtin_memcmp(s.scratch,s.image,s.bytes) || !matches() || !tablesMatch() ||
            !transfer(s.instance+firstContext::pointer,zero,8,Op::put) ||
            !select(0) || !flush(UploadSync::visibility) || !flush(UploadSync::invalidate))
            return false;
        constexpr size_t at=firstContext::pointer, next=at+8;
        if (!transfer(s.instance,s.first->instance,at,Op::compare) ||
            !transfer(s.instance+at,zero,8,Op::compare) ||
            !transfer(s.instance+next,s.first->instance+next,page-next,Op::compare) || !tablesMatch() ||
            !select(0) || !enter(in)) return false;
        source=image;
        return true;
    }
};

bool CardOwner::install(const Hold &h,const initial::Input &in,InstanceViews &out) {
    auto &s=store_;
    if (s.pass!=Pass::empty || !servicing_ || contextReady_ || apertureReady_ ||
        unit_!=Unit::sec2 || !same(h) || !same(in.grant) || !provider()) return invalidate();
    s.pass=Pass::writing;
    Placement p{};
    gr::Workspace w{};
    if (!in.arena.initial(in.grant,in.channel,in.binding,p,w)) return invalidate();
    const auto &m=p.storage;
    const auto &banks=pins_.layout.banks;
    const auto n=in.arena.initialBytes(in.grant);
    const auto instance=m.slots.instanceVram;
    const auto end=pins_.layout.instance.offset;
    if (n<page || n>gr::maxContext || n%4 || instance!=banks.shadowStart+banks.allocationBytes ||
        instance>=end || end-instance<=page || m.scratch.offset<=instance+page ||
        m.scratch.offset>=end || m.scratch.bytes!=firstContext::prefix+((n+page-1)&~(size_t(page)-1)) ||
        m.scratch.bytes>end-m.scratch.offset || p.workspace.offset!=m.scratch.offset+m.scratch.bytes ||
        p.workspace.bytes>end-p.workspace.offset || p.workspace.bytes!=w.bytes ||
        p.temporary.offset!=p.workspace.offset+p.workspace.bytes ||
        !barrier::fits(p.temporary.offset) || !p.temporary.bytes || p.temporary.bytes%page ||
        p.temporary.bytes>initial::capacity*page || p.temporary.bytes>end-p.temporary.offset ||
        p.temporary.offset+p.temporary.bytes>(uint64_t{1}<<40) ||
        w.context.va<=w.buffers.pagePool.va || w.context.extent>=w.bytes) return invalidate();
    s.arena=&in.arena;
    s.channel=&in.channel;
    s.bytes=n;
    s.instance=instance;
    s.root=p.temporary.offset;
    s.temporary=p.temporary.bytes;
    s.base=m.scratch.offset;
    s.scratchEnd=p.workspace.offset;
    s.working=p.workspace.offset+w.tables*page;
    s.length=w.buffers.patch.va-w.buffers.pagePool.va;
    if (s.working>=s.root || !s.length || s.length%page || s.length>=s.root-s.working)
        return invalidate();
    s.binding=in.binding;
    s.first=static_cast<initial::Mirror *>(IOMalloc(sizeof(*s.first)));
    s.second=static_cast<initial::Mirror *>(IOMalloc(sizeof(*s.second)));
    s.scratch=static_cast<uint8_t *>(IOMalloc(n));
    s.image=static_cast<uint8_t *>(IOMalloc(n));
    if (!s.first || !s.second || !s.scratch || !s.image || !same(h) ||
        !InstanceIO(*this,h,Pass::writing,0).put(in)) return invalidate();
    s.pass=Pass::installed;
    out={s.first,s.second};
    return true;
}

bool CardOwner::header(const Hold &h,const initial::Input &in) {
    auto &s=store_;
    if (s.pass!=Pass::installed) return invalidate();
    s.pass=Pass::binding;
    if (!InstanceIO(*this,h,s.pass,s.binding.instance).prepare(in)) return invalidate();
    s.pass=Pass::bound;
    return true;
}

bool CardOwner::generate(const Hold &h,const initial::Input &in,gr::fecs::Binding &out) {
    auto &s=store_;
    if (!contextReady_ || s.pass!=Pass::bound) return invalidate();
    s.pass=Pass::checking;
    if (!InstanceIO(*this,h,s.pass,s.binding.instance).binding(in,out)) return invalidate();
    s.pass=Pass::generated;
    return true;
}

bool CardOwner::saved(const Hold &h,const initial::Input &in,SavedViews &out) {
    auto &s=store_;
    if (!contextReady_ || s.pass!=Pass::generated) return invalidate();
    s.pass=Pass::saving;
    uint64_t image=0;
    if (!InstanceIO(*this,h,s.pass,s.binding.instance&~(1u<<31)).capture(in,image)) return invalidate();
    s.pass=Pass::saved;
    out={0,{s.scratch,s.bytes},{s.image,s.bytes},image};
    return true;
}
