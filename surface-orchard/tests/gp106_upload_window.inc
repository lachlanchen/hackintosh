// SPDX-License-Identifier: MIT
// Back the actual volatile PRAMIN loop with a single changing aperture.
// The independent framebuffer also covers unused channels and guard bytes.
namespace windowtest {
namespace pr=chan::pramin;
namespace pf=chan::fifo;
#ifdef ORCHARD_UPLOAD_SYNC
static constexpr unsigned uploadCases=56;
#else
static constexpr unsigned uploadCases=35;
#endif
static struct Vram {
#ifdef ORCHARD_INSTANCE_WINDOW
    bool fromFecs;
#endif
#ifdef ORCHARD_DEVICE_WINDOW
    alignas(4096) uint32_t dma[1024];
    bool scheduling;
    unsigned route,stage,commands,pending,inflight,denied;
    void execute();
#endif
    alignas(4096) uint32_t control[1024],slot[1024],window[pr::span/4];
    static constexpr unsigned index=pr::selector%4096/4;
    std::vector<uint8_t> ram,expected;
    uint64_t low,instance,userd,list,workspace,active;
    size_t length;
    unsigned fault,ops,drains,visible,finishes,switches;
    bool drained;
#ifdef ORCHARD_UPLOAD_SYNC
    alignas(4096) uint32_t cache[1024];
    uint64_t root;
    unsigned sequence;
#endif
    Queued *nested;
    Engine *cancel;
    uint8_t *at(uint64_t offset) {
        assert(offset>=low && offset-low<ram.size());
        return ram.data()+(offset-low);
    }
    void flip(uint64_t offset) {
        if (offset>=active && offset-active<pr::span) {
            auto *bytes=reinterpret_cast<uint8_t *>(window);
            bytes[offset-active]^=1;
        } else *at(offset)^=1;
    }
    void save() {
        if (active) std::memcpy(at(active),window,pr::span);
    }
    void map() {
        const uint64_t next=uint64_t(control[index])<<16;
        if (active==next) return;
        assert(drained || fault==20);
        drained=false;
        save();
        assert(!next || (!(next%pr::span) && next>=low &&
                         next+pr::span<=low+ram.size()));
        active=next;
        if (next) std::memcpy(window,at(next),pr::span);
        ++switches;
    }
    void reset(Queued &q,Engine &engine,const graph::Input &in,const chan::Image &base,
               const graph::Overlay &overlay,const std::vector<uint8_t> &mirror,unsigned error) {
        const auto &s=in.slots;
        instance=s.instanceVram;
#ifdef ORCHARD_UPLOAD_SYNC
        root=in.maps.training[orchard::pascal::vm::root];
        sequence=0;
#endif
        userd=s.userdPoolVram+s.channel*chan::userdBytes;
        list=s.userdPoolVram+((s.capacity*chan::userdBytes+4095)&~4095u);
        workspace=in.reservation.offset;
        length=mirror.size();
#ifdef ORCHARD_INSTANCE_WINDOW
        if (fromFecs) {
            assert(low==(instance&~(pr::span-1)) && !active && !control[index] &&
                   !slot[2] && !slot[3] && ram==expected);
            fromFecs=false;
        } else
#endif
        {
            low=instance&~(pr::span-1);
            ram.assign((workspace+length+4096-low+pr::span-1)&~(pr::span-1),0xc7);
            std::memcpy(at(instance),initial1.instance,4096);
            std::memset(at(instance+0x210),0,8);
            std::memset(at(userd),0,chan::userdBytes);
            std::memset(at(list),0,4096);
        }
        expected=ram;
        std::memcpy(expected.data()+(instance-low),overlay.instance,4096);
        std::memcpy(expected.data()+(list-low),base.runlist,sizeof(base.runlist));
        std::memcpy(expected.data()+(workspace-low),mirror.data(),length);
        active=0;
        ops=drains=visible=finishes=switches=0;
        drained=false;
        std::memset(control,0,sizeof(control));
        std::memset(slot,0,sizeof(slot));
#ifdef ORCHARD_DEVICE_WINDOW
        std::memset(dma,0,sizeof(dma));
        scheduling=false;
        route=stage=commands=pending=inflight=denied=0;
#endif
        fault=error;
        nested=&q;
        cancel=&engine;
    }
} ap;

#ifdef ORCHARD_UPLOAD_SYNC
#include "gp106_upload_io.inc"
#endif

bool Host::aperture(const Hold &h,frame::Grant g,UploadViews &v) {
    assert(h.unit==Unit::sec2 && service && txn.phase==3 && !ap.ops && g.channel==1);
    v={{ap.control,0x1000,4096},{ap.slot,pf::slotPage(g.channel),4096},
       {ap.window,pr::data,pr::span},g.generation,g.ticket
#ifdef ORCHARD_UPLOAD_SYNC
       ,{ap.cache,0x70000,4096}
#ifdef ORCHARD_DEVICE_WINDOW
       ,{ap.dma,0x3000,4096}
#endif
#endif
    };
    switch (ap.fault) {
    case 1: return false;
    case 2: ++v.ticket; break;
    case 3: --v.generation; break;
    case 4: v.selector.words=fe; break;
    case 5: v.slot.words=ap.control; break;
    case 6: --v.data.length; break;
    case 7: ++v.data.words; break;
    case 8: v.data.words=ap.slot; break;
    case 9: ++v.data.barOffset; break;
    case 10: v.data.words=nullptr; break;
    case 11: ap.slot[2]=1; break;
    case 12: fe[0xb00/4]|=0x80000000; break;
    case 13: reg(pf::preempt)=pf::pending; break;
    case 14: ap.flip(ap.instance+0x210); break;
    case 15: ap.flip(ap.instance+0x200); break;
    case 16: ap.flip(ap.userd+511); break;
    case 17: ap.flip(ap.list+4095); break;
    case 18: ++v.selector.barOffset; break;
    case 19: --v.slot.length; break;
    case 20: ap.control[ap.index]=pr::window(ap.instance); break;
#ifdef ORCHARD_UPLOAD_SYNC
    case 35: v.cache.words=nullptr; break;
    case 36: --v.cache.length; break;
    case 37: v.cache.barOffset+=4096; break;
    case 38: v.cache.words=ap.control; break;
    case 39: v.cache.words=ap.slot; break;
    case 40: v.cache.words=ap.window+1024; break;
    case 41: v.cache.words=fb; break;
#endif
    }
    return true;
}

bool Host::owns(const Hold &h,frame::Grant g,const UploadViews &v) {
    assert(h.unit==Unit::sec2 && v.generation==g.generation && v.ticket==g.ticket);
    assert(v.selector.words==ap.control && v.slot.words==ap.slot && v.data.words==ap.window);
#ifdef ORCHARD_UPLOAD_SYNC
    assert(v.cache.words==ap.cache);
#endif
    ap.map();
#ifdef ORCHARD_DEVICE_WINDOW
    assert(v.dma.words==ap.dma);
    if (ap.scheduling) ap.execute();
#endif
    if (++ap.ops==23) {
        switch (ap.fault) {
        case 21: return false;
        case 22: d.time+=10000001; break;
        case 23: d.time-=2; break;
        case 24: ap.cancel->cancel(); break;
        case 25: assert(ap.nested->upload(backing)==UploadResult::refused); return false;
        }
    }
    return true;
}

bool Host::synchronize(const Hold &h,frame::Grant g,const UploadViews &v,UploadSync action) {
    assert(h.unit==Unit::sec2 && v.generation==g.generation && v.ticket==g.ticket);
#ifdef ORCHARD_UPLOAD_SYNC
    assert(ap.sequence==(action==UploadSync::visibility ? 12u : 4u));
    ap.sequence=0;
#endif
#ifdef ORCHARD_DEVICE_WINDOW
    if (ap.scheduling) {
        if (action==UploadSync::drain) {
            assert(!ap.slot[2] && !(ap.slot[3]&1));
            ap.drained=true;
        } else if (action==UploadSync::visibility) {
            if (ap.active) {
                assert(ap.stage==3 && ap.slot[2] && (ap.slot[3]&1));
                ++ap.inflight;
            } else assert(!ap.slot[2] && !(ap.slot[3]&1));
        } else {
            assert(action==UploadSync::invalidate && !ap.active &&
                   !ap.slot[2] && !(ap.slot[3]&1) && ap.finishes==1);
            ++ap.finishes;
        }
        if (ap.denied==unsigned(action)+1) return false;
        return true;
    }
#endif
    if (action==UploadSync::drain) {
        ap.drained=true;
        if (++ap.drains==2 && ap.fault==26) return false;
    } else if (action==UploadSync::visibility) {
        ap.save();
        if (++ap.visible==1) {
            if (ap.fault==27) ap.flip(ap.instance+0x210);
            if (ap.fault==28) return false;
        } else {
            assert(ap.visible==2);
            switch (ap.fault) {
            case 29: ap.flip(ap.workspace); break;
            case 30: ap.flip(ap.workspace+ap.length-1); break;
            case 31: ap.flip(ap.list+4095); break;
            case 32: ap.flip(ap.userd); break;
            case 33: ap.flip(ap.instance+0x213); break;
            }
        }
    } else {
        assert(action==UploadSync::invalidate && !ap.active && ap.visible==2 && !ap.finishes++);
        if (ap.fault==34) return false;
    }
    return true;
}

static bool transferTest(Trial<> &t,Queued &q,const graph::Input &in,const chan::Image &base,
                         const graph::Overlay &overlay,const std::vector<uint8_t> &mirror,
                         unsigned fault) {
    ap.reset(q,t.engine,in,base,overlay,mirror,fault);
    Receiver receiver;
    UploadResult r=UploadResult::pending;
    unsigned n=0;
    while (r==UploadResult::pending) {
        assert(!q.deliver(backing,receiver) && !q.retire(backing) && !receiver.deliveries);
        assert(++n<=3+2*((mirror.size()/4096+7)/8));
        r=q.upload(backing);
    }
    const auto ops=ap.ops;
    assert(q.upload(backing)==UploadResult::refused && ops==ap.ops);
    if (fault) {
        assert(r==UploadResult::refused && !t.driver.usable());
        assert(!q.deliver(backing,receiver) && !receiver.deliveries && !q.retire(backing));
        return false;
    }
    assert(r==UploadResult::ready && ap.switches>3 && ap.drains>=ap.switches &&
           ap.finishes==1 && !ap.control[ap.index] && ap.ram==ap.expected);
    std::printf("Compared %zu workspace bytes, 4096 instance bytes, one 16-byte list, %u turns, %u switches.\n",
                mirror.size(),n,ap.switches);
    return true;
}
}
