// SPDX-License-Identifier: MIT
// Only the isolated upload object includes this file. There is no interface
// to supply a controller word, size, GPU address, or source of bytes.
template<class Words>
bool QueueWindow<Words>::startUpload(const Backing &b,const gr::Input &in) {
    namespace p=channel::pramin;
    auto &t=transfer_;
    auto &v=t.views;
    const auto g=space_.grant_;
    const auto &s=in.slots;
    gr::Reservation list{};
#ifdef ORCHARD_UPLOAD_SYNC
    uint64_t entry=0;
    __builtin_memcpy(&entry,layout_.instance+0x200,sizeof(entry));
    const auto root=maps_.training[vm::root];
    if (!barrier::fits(root) || entry!=(root|0xc06) ||
        !controller_.hold_.views.regions.exact(barrier::control&~(page-1))) return false;
#endif
    if (!space_.arena_.runlist(g,in,list) || list.bytes!=page || list.offset%page ||
        !length_ || length_%page || length_!=in.reservation.bytes ||
        !gr::inspect(in,base_,layout_,workspace_,length_) ||
        !owner_.aperture(controller_.hold_,g,v) || !same(b) ||
        v.generation!=g.generation || v.ticket!=g.ticket ||
        !v.selector.exact(p::selector&~(page-1)) ||
        !v.slot.exact(channel::fifo::slotPage(g.channel)) ||
        v.data.length!=p::span || v.data.barOffset!=p::data ||
        (reinterpret_cast<uintptr_t>(v.data.words)&(page-1))) return false;

    const auto apart=[](const volatile void *a,size_t n,const volatile void *other,size_t m) {
        const auto x=reinterpret_cast<uintptr_t>(a), y=reinterpret_cast<uintptr_t>(other);
        return x && y && x<=UINTPTR_MAX-n && y<=UINTPTR_MAX-m && (x<y ? y-x>=n : x-y>=m);
    };
    auto disjoint=[&](const volatile uint32_t *a,size_t n) {
        auto distinct=[&](IOBufferMemoryDescriptor *mem) {
            return apart(a,n,mem->getBytesNoCopy(),mem->getLength());
        };
        return apart(a,n,this,sizeof(*this)) && graphics_.disjoint(a,n) &&
            apart(a,n,workspace_,length_) && apart(a,n,in.golden.data,in.golden.bytes) &&
            distinct(pin_.memory) && distinct(held_.data) && distinct(held_.fifo);
    };
    if (!disjoint(v.data.words,p::span) || !disjoint(v.selector.words,page) ||
        !disjoint(v.slot.words,page) || v.selector.words==v.slot.words ||
        !apart(v.data.words,p::span,v.selector.words,page) ||
        !apart(v.data.words,p::span,v.slot.words,page)) return false;
#ifdef ORCHARD_UPLOAD_SYNC
    if (!v.cache.exact(barrier::flush::base) || !disjoint(v.cache.words,page) ||
        v.cache.words==v.slot.words || v.cache.words==v.selector.words ||
        !apart(v.data.words,p::span,v.cache.words,page)) return false;
#ifdef ORCHARD_DEVICE_WINDOW
    if (!v.dma.exact(copy::status::dmaPage) || !disjoint(v.dma.words,page) ||
        v.dma.words==v.slot.words || v.dma.words==v.selector.words || v.dma.words==v.cache.words ||
        !apart(v.data.words,p::span,v.dma.words,page)) return false;
#endif
#endif
    t.instance=s.instanceVram;
    t.userd=s.userdPoolVram+s.channel*channel::userdBytes;
    t.list=list.offset;
#ifdef ORCHARD_UPLOAD_PORT
    // The scheduler cannot move the aperture away from its live USERD.
    if (!p::window(t.userd) || p::window(t.userd)!=p::window(t.list) ||
        t.userd/page==t.list/page || !graphics_.fifoPage().exact(channel::fifo::global)) return false;
#endif
    t.workspace=in.reservation.offset;
    t.start=controller_.last_;
    return flush(b,UploadSync::drain);
}

template<class Words>
bool QueueWindow<Words>::uploadHeld(const Backing &b) {
    firmware::sec2boot::Stamp now{};
    const auto &h=controller_.hold_;
    auto &last=controller_.last_;
    if (!live(b) || space_.phase_!=Phase::training || !graphics_.inactive(h) || !live(b) ||
        !owner_.owns(h,space_.grant_,transfer_.views) || !live(b) ||
        !owner_.held(h,nullptr,now) || !live(b) ||
        now.generation!=h.attempt.generation || now.us<last ||
        now.us-transfer_.start>10000000) return false;
    last=now.us;
    return true;
}

template<class Words>
bool QueueWindow<Words>::selected() const {
    const auto &v=transfer_.views;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const bool ok=v.selector.words[channel::pramin::selector%page/4]==transfer_.selector &&
        !v.slot.words[channel::fifo::slot(space_.grant_.channel)%page/4];
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return ok;
}

#ifdef ORCHARD_UPLOAD_SYNC
template<class Words>
bool QueueWindow<Words>::BarrierIO::active() {
#ifdef ORCHARD_DEVICE_WINDOW
    if (liveId) {
        bool idle=false;
        return q.observed(b,*liveId,idle,stopped,expected) &&
            (stopped || q.graphics_.resident(q.controller_.hold_,*liveId,q.transfer_.views.slot)) &&
            q.controller_.last_>=started && q.controller_.last_-started<barrier::budgetUs;
    }
#endif
    return q.same(b) && q.uploadHeld(b) && q.controller_.last_>=started &&
        q.controller_.last_-started<barrier::budgetUs && q.selected();
}

template<class Words>
bool QueueWindow<Words>::BarrierIO::read(uint32_t address,uint32_t &value) {
    const bool mmu=address==barrier::control;
    if (!mmu && address!=barrier::fb && address!=barrier::dirty && address!=barrier::evict) return false;
    if (!active()) return false;
    const auto view=mmu ? q.controller_.hold_.views.regions : q.transfer_.views.cache;
    return view.exact(address&~(page-1)) && Words::read(view,address%page,value) && active();
}

template<class Words>
bool QueueWindow<Words>::BarrierIO::write(uint32_t address,uint32_t value) {
    const bool mmu=address==barrier::pdb || address==barrier::command;
    if (mmu) {
#ifdef ORCHARD_DEVICE_WINDOW
        const bool allowed=liveId ? stopped && !expected && liveId->root==q.maps_.training[vm::root] :
                                     q.transfer_.stage==Stage::finish && !q.transfer_.selector;
        if (!allowed ||
#else
        if (q.transfer_.selector || q.transfer_.stage!=Stage::finish ||
#endif
            (address==barrier::pdb ? value!=barrier::directory(q.maps_.training[vm::root])
                                   : value!=barrier::allVA)) return false;
    } else if (value!=barrier::flush::request ||
               (address!=barrier::fb && address!=barrier::dirty && address!=barrier::evict)) return false;
    if (!active()) return false;
    const auto view=mmu ? q.controller_.hold_.views.regions : q.transfer_.views.cache;
    return view.exact(address&~(page-1)) && Words::write(view,address%page,value) && active();
}

template<class Words>
bool QueueWindow<Words>::BarrierIO::pause(unsigned us) {
    if ((us!=barrier::fifoDelay && us!=barrier::flush::delayUs) || !active()) return false;
#ifdef KERNEL
    IODelay(us);
#endif
    return active();
}
#endif

template<class Words>
bool QueueWindow<Words>::flush(const Backing &b,UploadSync action) {
#ifdef ORCHARD_UPLOAD_SYNC
    if (!uploadHeld(b) || !selected()) return false;
    BarrierIO bus{*this,b,controller_.last_};
    return barrier::complete(bus,action,maps_.training[vm::root]) && bus.active() &&
#else
    return uploadHeld(b) && selected() &&
#endif
        owner_.synchronize(controller_.hold_,space_.grant_,transfer_.views,action) &&
        uploadHeld(b) && selected();
}

template<class Words>
bool QueueWindow<Words>::select(const Backing &b,uint32_t target) {
    auto &t=transfer_;
    if (t.selector==target) return uploadHeld(b) && selected();
    if (!flush(b,UploadSync::drain)) return false;
    t.views.selector.words[channel::pramin::selector%page/4]=target;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    t.selector=target;
    return uploadHeld(b) && selected();
}

// The initial VRAM root follows the reserved workspace. FECS saved the
// template and the owner cleared its context pointer. Check that precise
// instance image before replacing it, not just an apparently idle channel.
template<class Words>
bool QueueWindow<Words>::visit(const Backing &b,Region region,Access access) {
    namespace p=channel::pramin;
    const auto &t=transfer_;
    const bool work=region==Region::workspace,userd=region==Region::userd;
    const bool list=region==Region::list,writing=access==Access::write;
    if (work && (t.cursor>=length_ || t.cursor%page)) return false;
    const uint64_t address=work ? t.workspace+t.cursor : list ? t.list : userd ? t.userd : t.instance;
    const auto *source=work ? workspace_+t.cursor : list ? base_.runlist : layout_.instance;
    const unsigned n=userd ? channel::userdBytes : list && writing ? sizeof(base_.runlist) : page;
    if ((userd && access!=Access::empty) || (address%page)+n>page ||
        !select(b,p::window(address))) return false;
    auto *memory=t.views.data.words+address%p::span/4;
    for (unsigned off=0;off<n;off+=4) {
        if (!(off%64) && !selected()) return false;
        uint32_t value=0;
        if (access==Access::temporary) {
            const auto at=off&~7u;
            const uint64_t expected=at==0x200 ? (t.workspace+length_)|0xc00 :
                                    at==0x208 ? vaLimit-1 : 0;
            value=uint32_t(expected>>(8*(off%8)));
        } else if (access!=Access::empty && (!list || off<sizeof(base_.runlist))) {
            __builtin_memcpy(&value,source+off,sizeof(value));
        }
        if (writing) memory[off/4]=value;
        else if (memory[off/4]!=value) return false;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return uploadHeld(b) && selected();
}

template<class Words>
bool QueueWindow<Words>::batch(const Backing &b,const gr::Input &in) {
    auto &t=transfer_;
    auto vacant=[&] {
        return visit(b,Region::instance,Access::temporary) &&
            visit(b,Region::list,Access::empty) && visit(b,Region::userd,Access::empty);
    };
    switch (t.stage) {
    case Stage::acquire:
        if (!startUpload(b,in) || !vacant()) return false;
        t.stage=Stage::fill;
        return true;
    case Stage::fill:
    case Stage::compare: {
        // Yield between bounded groups. Compare only after *all* writes
        // have completed, so aliases across different MiB windows fail too.
        const bool writing=t.stage==Stage::fill;
        for (unsigned i=0;i<8 && t.cursor<length_;++i) {
            if (!visit(b,Region::workspace,writing ? Access::write : Access::read)) return false;
            t.cursor+=page;
        }
        if (t.cursor==length_) {
            t.stage=writing ? Stage::publish : Stage::finish;
            t.cursor=0;
        }
        return true;
    }
    case Stage::publish:
        if (!flush(b,UploadSync::visibility) || !vacant() ||
            !visit(b,Region::list,Access::write) || !visit(b,Region::instance,Access::write) ||
            !flush(b,UploadSync::visibility)) return false;
        t.stage=Stage::compare;
        return true;
    case Stage::finish:
        if (!visit(b,Region::list,Access::read) || !visit(b,Region::userd,Access::empty) ||
            !visit(b,Region::instance,Access::read) || !select(b,0) ||
            !flush(b,UploadSync::invalidate) || !gr::inspect(in,base_,layout_,workspace_,length_))
            return false;
        t.stage=Stage::ready;
        return true;
    case Stage::ready: return false;
    }
    return false;
}

template<class Words>
UploadResult QueueWindow<Words>::upload(const Backing &b) {
    Turn worker(busy_);
    if (!worker || phase_!=Progress::composed || transfer_.stage==Stage::ready)
        return UploadResult::refused;
    Turn boot(controller_.boot().busy_);
    const auto *in=graphics_.channel();
    if (!boot || !saved(in) || !verify(b,false,true) || !saved(in) ||
        !batch(b,*in) || !same(b) || !saved(in)) {
        fail();
        return UploadResult::refused;
    }
    return transfer_.stage==Stage::ready ? UploadResult::ready : UploadResult::pending;
}
