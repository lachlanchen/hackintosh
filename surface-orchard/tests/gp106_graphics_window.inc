// SPDX-License-Identifier: MIT
// RAM-only FECS/GPCCS model, sharing one lifetime with the SEC2 fixture.
extern "C" void reference_graphics(uint32_t *,uint32_t,uint32_t,uint64_t,uint64_t,uint64_t);
namespace windowtest {
namespace graph=orchard::pascal::gr;
namespace init=frame::initial;
namespace chan=orchard::pascal::channel;
using Graphics=GraphicsWindow<Bus>;
using GState=Graphics::State;
enum class GrFault {
    none, noOwner, wrongBase, null, tooShort, duplicate, secAlias, fbAlias, unaligned,
    scrub, running, stale, badDma, badIdle, dead, notCleared, lost, timeout, back, wrongGeneration,
    bootReply, oddSize, badRoute, badData, badTag, beforeInstall, badTable, sameMirror,
    badPointer, nullMirror, pending, bindError, others, busy, changed, newOwner, saveError,
    invalid, reset, notClearedPointer, badRead, overlapping, shorter, badBind, badSave,
#ifdef ORCHARD_INSTANCE_WINDOW
    noAddress, wrongAddress, virtualAddress, wrappedAddress, fullScratch, shortCopy, firstChanged, lastChanged,
#endif
    switchOff
};
static struct Transaction {
    GrFault fault;
    unsigned n, reads, phase, wait;
    uint32_t log[48], reply;
    uint64_t fb,va,pointer;
} txn;
static init::Mirror initial1,initial2;
static constexpr size_t imageBytes=0x10000;
static uint8_t scratch[graph::fecs::reserved+imageBytes],image[imageBytes];

bool Host::graphics(const Hold &h,GraphicsViews &v) {
    assert(service && d.events && ring.acks==3 && h.views.unit.words==sec);
    v={{fe,0x409000,4096},{gp,0x41a000,4096}};
    switch (txn.fault) {
    case GrFault::noOwner: return false;
    case GrFault::wrongBase: ++v.fecs.barOffset; break;
    case GrFault::null: v.fecs.words=nullptr; break;
    case GrFault::tooShort: v.gpccs.length=4095; break;
    case GrFault::duplicate: v.gpccs.words=fe; break;
    case GrFault::secAlias: v.fecs.words=sec; break;
    case GrFault::fbAlias: v.gpccs.words=fb; break;
    case GrFault::unaligned: ++v.fecs.words; break;
    case GrFault::scrub: gp[0x10c/4]=2; break;
    case GrFault::running: fe[0x100/4]|=2; break;
    case GrFault::stale: fe[0x800/4]=1; break;
    case GrFault::badDma: gp[0x10c/4]=0xdead0000; break;
    case GrFault::badIdle: fe[0x100/4]=0xbad00000; break;
    case GrFault::dead: gp[0x100/4]=UINT32_MAX; break;
    default: break;
    }
    return d.event();
}
bool Host::stable(const Hold &h,const GraphicsViews &v) {
    assert(h.attempt.reset==d.epoch.reset && v.fecs.words==fe && v.gpccs.words==gp);
    if (txn.fault==GrFault::lost && txn.n==11) return false;
    if (txn.n==5) {
        if (txn.fault==GrFault::timeout) d.time+=2000000;
        if (txn.fault==GrFault::back) d.time-=2;
        if (txn.fault==GrFault::wrongGeneration) d.fault=Fault::stale;
    }
    return d.event();
}
bool Host::install(const Hold &,const init::Input &in,InstanceViews &v) {
    assert(txn.phase==0 && txn.n==17);
    if (txn.fault==GrFault::beforeInstall) return false;
    assert(init::encode(in,initial1));
    initial2=initial1;
    v={&initial1,&initial2};
    txn.fb=in.channel.slots.instanceVram;
    txn.pointer=in.binding.pointer;
    txn.va=(txn.pointer&~uint64_t(4))-graph::fecs::reserved;
    ++txn.phase;
    switch (txn.fault) {
    case GrFault::badTable: initial2.tables[0]^=1; break;
    case GrFault::sameMirror: v.second=v.first; break;
    case GrFault::badPointer: initial1.instance[0x210]^=1; break;
    case GrFault::nullMirror: v.first=nullptr; break;
    case GrFault::busy: fe[0xb00/4]=0x80000111; break;
    default: break;
    }
    return d.event();
}
bool Host::generate(const Hold &,const init::Input &in,graph::fecs::Binding &result) {
    assert(txn.phase==1 && txn.n==20 && fe[0xb00/4]==in.binding.instance);
    ++txn.phase;
    result=in.binding;
    if (txn.fault==GrFault::changed) ++result.pointer;
    if (txn.fault==GrFault::newOwner) ++fe[0xb00/4];
    return d.event();
}
bool Host::saved(const Hold &,const init::Input &in,SavedViews &v) {
    assert(txn.phase==2 && txn.n==24 && fe[0xb00/4]==(in.binding.instance&0x7fffffff));
    ++txn.phase;
    auto *gold=scratch+graph::fecs::reserved;
    gold[0x100]=7;
    std::memcpy(image,gold,imageBytes);
#ifdef ORCHARD_INSTANCE_WINDOW
    frame::Placement initial{};
    graph::Workspace workspace{};
    assert(in.arena.initial(in.grant,in.channel,in.binding,initial,workspace));
    v={0,{gold,imageBytes},{image,imageBytes},initial.storage.scratch.offset+graph::fecs::reserved};
#else
    v={0,{scratch,sizeof(scratch)},{image,imageBytes}};
#endif
    switch (txn.fault) {
    case GrFault::notClearedPointer: v.pointer=in.binding.pointer; break;
    case GrFault::badRead: ++image[0x101]; break;
    case GrFault::overlapping: v.context.p=gold; break;
    case GrFault::shorter: --v.scratch.size; break;
#ifdef ORCHARD_INSTANCE_WINDOW
    case GrFault::noAddress: v.vram=0; break;
    case GrFault::wrongAddress: v.vram-=graph::fecs::reserved; break;
    case GrFault::virtualAddress: v.vram=in.binding.pointer; break;
    case GrFault::wrappedAddress: v.vram=UINT64_MAX-4095; break;
    case GrFault::fullScratch: v.scratch={scratch,sizeof(scratch)}; break;
    case GrFault::shortCopy: --v.context.size; break;
    case GrFault::firstChanged: image[0]^=1; break;
    case GrFault::lastChanged: image[imageBytes-1]^=1; break;
#endif
    case GrFault::switchOff: d.time+=2000000; break;
    default: break;
    }
    return d.event();
}

bool Host::graphicsIO(Page p,uint32_t offset,bool write,uint32_t &value) {
    const bool front=p.words==fe;
    auto &r=p.words[offset/4];
    if (!write) {
        ++txn.reads;
        if (front && offset==0x800 && txn.reply && !txn.wait--) {
            r=txn.reply;
            txn.reply=0;
        }
        value=r;
        return d.event();
    }
    assert(txn.n<24);
    txn.log[2*txn.n]=uint32_t(p.barOffset+offset);
    txn.log[2*txn.n+1]=value;
    ++txn.n;
    r=value;
    if (txn.n==5) {
        txn.reply=txn.fault==GrFault::bootReply ? 2 : 1;
        txn.wait=1;
    } else if (front && offset==0x800 && txn.fault==GrFault::notCleared && txn.n==9) {
        r=1;
    } else if (front && offset==0xb00 && txn.fault==GrFault::reset) {
        r=value|0x80000000;
    } else if (front && offset==0x504) {
        assert(!txn.reply);
        txn.wait=1;
        const uint32_t old=fe[0x800/4];
        auto &ctx=fe[0xb00/4];
        switch (value) {
        case 0x21: break;
        case 0x10: txn.reply=txn.fault==GrFault::oddSize ? imageBytes+1 : imageBytes; break;
        case 0x16: txn.reply=0x3000; break;
        case 0x25: txn.reply=0x2800; break;
        case 3:
            if (txn.fault==GrFault::pending) { d.time+=2000000; break; }
            ctx=fe[0x500/4]+(txn.fault==GrFault::others);
            txn.reply=old|(txn.fault==GrFault::bindError ? 0x30 : 0x10);
            if (txn.fault==GrFault::badBind) txn.reply=0xbad00010;
            break;
        case 9:
            if (txn.fault==GrFault::invalid) ++ctx;
            txn.reply=old|(txn.fault==GrFault::saveError ? 3 : 1);
            if (txn.fault==GrFault::badSave) txn.reply=0xdead0001;
            break;
        default: assert(false);
        }
    }
    return d.event();
}

template<class Controller>
static bool runGraphics(Controller &g,GrFault fault,bool full=false,bool fromCard=false) {
    if (!g.begin(backing)) return false;
    for (unsigned i=0;i<(full ? 8192u : 32u) && g.state()!=GState::complete;++i) {
        assert(!g.channel());
        if (g.state()==GState::sized) {
            graph::Routing route{};
            route.first={1,40,0x136000a1,5,{{0x409604,1},{0x502608,1},
                         {0x500c30,1},{0x500c34,0},{0x500c38,0}}};
            if (full) route.first={1,40,0x136000a1,9,{{0x409604,2},{0x502608,5},
                {0x500c30,3},{0x500c34,4},{0x500c38,24},{0x50a608,5},
                {0x508c30,1},{0x508c34,6},{0x508c38,24}}};
            route.second=route.first;
            ++route.second.ordinal;
            assert(graph::distribution(route.first,route.second,route.image));
            chan::Mappings maps{};
            maps.fifoIOVA=3*4096;
            for (unsigned j=0;j<orchard::pascal::vm::pages;++j) maps.training[j]=(4+j)*4096;
            if (fault==GrFault::badRoute) ++route.second.generation;
            if (fault==GrFault::badData) maps.training[1]=backing.load[1];
#ifdef ORCHARD_QUEUE_WINDOW
            if constexpr (std::is_same_v<Controller,QueueWindow<Bus>>) {
                if (!g.place(backing,route)) return false;
            } else
#endif
            if (!g.place(backing,route,maps,fault==GrFault::badTag ? 0 : 1)) return false;
            route={};
            maps={};
        } else if (!g.step(backing)) return false;
    }
    assert(g.state()==GState::complete && g.channel() && g.channel()->golden.data &&
           (g.channel()->golden.data!=image)==fromCard &&
           g.channel()->golden.bytes==imageBytes && g.channel()->routing->second.ordinal==41);
    return true;
}

static unsigned checkGraphics(const Components &c,unsigned mode,GrFault fault,unsigned cut=0,
                              bool cancel=false,bool nested=false) {
    Trial<> t(c);
    assert(t.run(c,true));
    auto &h=t.host;
    auto &d=h.d;
    Graphics g(t.driver,h);
    const unsigned elapsed=d.calls;
    txn={};
    txn.fault=fault;
    const auto a=h.fe[0x100/4]=(mode&1) ? 64 : 0;
    const auto b=h.gp[0x100/4]=(mode&2) ? 64 : 0;
    if (cut) {
        d.cut=elapsed+cut;
        if (cancel) d.cancelTarget=&t.engine;
        d.nested=nested;
    }
    const bool ok=runGraphics(g,fault);
    if (ok!=(fault==GrFault::none && !cut))
        std::fprintf(stderr,"graphics: mode=%u fault=%u cut=%u writes=%u stage=%u state=%u\n",
                     mode,unsigned(fault),cut,txn.n,txn.phase,unsigned(g.state()));
    assert(ok==(fault==GrFault::none && !cut));
    if (ok) {
        assert(t.driver.space().channelArena() && txn.n==24 && txn.phase==3 && !txn.reply);
        uint32_t expected[48]{};
        reference_graphics(expected,a,b,txn.fb,txn.va,txn.pointer);
        assert(!std::memcmp(expected,txn.log,sizeof(expected)));
        t.engine.cancel();
    } else {
        if (fault!=GrFault::none && fault<=GrFault::dead) assert(!txn.n);
        if (cut) assert(d.failed && d.calls==elapsed+cut);
    }
    const unsigned calls=d.calls;
    assert(!g.channel() && !t.driver.space().channelArena() && !g.step(backing) && d.calls==calls);
    t.stopped();
    return calls-elapsed;
}
}

static void verifyGraphics(const Components &c) {
    using namespace windowtest;
    unsigned cuts=0,ops=0;
    for (unsigned mode=0;mode<4;++mode) {
        const auto calls=checkGraphics(c,mode,GrFault::none);
        ops+=txn.n+txn.reads;
        for (unsigned cut=1;cut<=calls;++cut) {
            checkGraphics(c,mode,GrFault::none,cut,false);
            checkGraphics(c,mode,GrFault::none,cut,true,mode>=2);
            cuts+=2;
        }
    }
    for (unsigned fault=1;fault<=unsigned(GrFault::switchOff);++fault)
        checkGraphics(c,0,GrFault(fault));
    std::printf("Graphics: 4 x 24 upstream writes, %u register operations, %u cuts, %u rejected cases. RAM only.\n",
                ops,cuts,unsigned(GrFault::switchOff));
}
