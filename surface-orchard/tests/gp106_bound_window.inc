// SPDX-License-Identifier: MIT
// Exercise the table runner using 22 independent pages of host RAM.
namespace windowtest {
namespace prog=graph::program;
namespace bound=graph::bound;
static uint8_t tableData[312*8+518*12+960*8+1536*8];
static prog::Tables tables;
static prog::Plan program;
static bool readTables() {
    if (std::fread(tableData,1,sizeof(tableData),stdin)!=sizeof(tableData)) return false;
    const auto *p=tableData;
    auto get=[&](size_t n) { Bytes b{p,n}; p+=n; return b; };
    tables={get(312*8),get(518*12),get(960*8),get(1536*8)};
    return prog::encode(tables,program);
}

enum class ContextFault {
    none, delayed, lateValue, noMapping, shortPage, stalePage, repeatedPage, controllerPage,
    missingTable, badProgram, badHeader, earlyRead, aliased, wrongReset, laterPair, badEngine,
    changedCapacity,
#ifdef ORCHARD_RECORD_WINDOW
    occupied, reserved,
#endif
    powerOff, idleStuck, bundleStuck, otherContext, fifoFault, badTimeout,
#ifdef ORCHARD_RECORD_WINDOW
    occupiedAfterStore, occupiedAtExit,
#endif
#ifdef ORCHARD_RESIDENT_WINDOW
    fifoBusy, switchBusy,
#endif
    droppedClear, lostRestore, duringWait, atEnd, lateReply, movedPlan
};
struct ContextModel {
    ContextFault fault;
    unsigned words,stores,waits,idles,clears,restores,at;
    uint32_t saved;
    bool wait;
    Snapshot a,b;
    uint8_t header[48];
    uint32_t trace[2*5000];
};
static ContextModel model;
alignas(4096) static uint32_t bar[ContextViews::count][1024];
static uint32_t &reg(unsigned key) {
    for (unsigned i=0;i<ContextViews::count;++i)
        if ((key&~4095u)==ContextViews::offsets[i]) return bar[i][(key&4095)/4];
    std::abort();
}

bool Host::bound(const Hold &h,const init::Input &in,ContextViews &v) {
    assert(txn.phase==1 && txn.n==20 && fe[0xb00/4]==in.binding.instance &&
           h.routes.ordinal==37 && !model.at);
    model.at=d.calls;
    for (unsigned i=0;i<ContextViews::count;++i)
        v.pages[i]={bar[i],ContextViews::offsets[i],4096};
    model.a=table(36);
    model.b=table(37);
    v.first=&model.a;
    v.second=&model.b;
    v.tables=&tables;
    v.plan=&program;
    model.header[0x1c]=1;
    v.header={model.header,sizeof(model.header)};
    switch (model.fault) {
    case ContextFault::noMapping: return false;
    case ContextFault::shortPage: --v.pages[3].length; break;
    case ContextFault::stalePage: v.pages[6].barOffset=0x409000; break;
    case ContextFault::repeatedPage: v.pages[5].words=bar[0]; break;
    case ContextFault::controllerPage: v.pages[7].words=gp; break;
    case ContextFault::missingTable: v.tables=nullptr; break;
    case ContextFault::badProgram: ++program.events[600].value; break;
    case ContextFault::badHeader: model.header[0x28]=1; break;
    case ContextFault::earlyRead: --v.header.size; break;
    case ContextFault::aliased: v.header.p=reinterpret_cast<const uint8_t *>(bar[3]); break;
    case ContextFault::wrongReset: model.a.device[0]=model.b.device[0]^=512; break;
    case ContextFault::laterPair: ++model.a.ordinal; ++model.b.ordinal; break;
    case ContextFault::badEngine: model.a.device[0]=model.b.device[0]|=10u<<26; break;
    case ContextFault::changedCapacity: model.a.channels=model.b.channels=128; break;
    default: break;
    }
    return d.event();
}

bool Host::boundIO(Page p,uint32_t offset,bool write,uint32_t &value) {
    assert(txn.phase==1 && txn.n==20 && model.at && !d.failed);
    const unsigned key=unsigned(p.barOffset)+offset;
    auto &slot=reg(key);
    assert(&slot==p.words+offset/4);
    auto &m=model;
    const auto f=m.fault;
    ++m.words;
    if (write) {
        assert(key>=0x400000 && m.stores<5000);
        m.trace[2*m.stores]=key;
        m.trace[2*m.stores+1]=value;
        ++m.stores;
        if (f==ContextFault::movedPlan && m.stores==1)
            program.events[prog::contextBegin+64].value^=0x12340000;
        if (key==0x404154) {
            if (!m.idles) assert(value==0x1800);
            else if (!m.clears) {
                ++m.clears;
                assert(!value);
                m.saved=slot;
                if (f==ContextFault::droppedClear) return d.event();
            } else {
                assert(!m.restores && value==m.saved);
                ++m.restores;
                if (f==ContextFault::lostRestore) return d.event();
            }
        }
        if (key==0x400200) m.wait=true;
        slot=value;
    } else {
        value=slot;
        if (key==0x200 && f==ContextFault::powerOff) value=0;
        if (key==0x2640 && f==ContextFault::fifoFault) value=0x40000000;
#ifdef ORCHARD_RECORD_WINDOW
        if (key==0x2640) {
            if (f==ContextFault::occupied) value=0x2000;
            if (f==ContextFault::reserved) value=0x4000;
            if (f==ContextFault::occupiedAfterStore && m.stores) value=0x3004;
            if (f==ContextFault::occupiedAtExit && m.restores) value=0x2007;
        }
#endif
#ifdef ORCHARD_RESIDENT_WINDOW
        if (key==0x2640 && f==ContextFault::fifoBusy) value=0x80000000;
        if (key==0x2640 && f==ContextFault::switchBusy) value=0x8000;
#endif
        if (key==0x40060c) {
            ++m.idles;
            if (m.idles==1 && f==ContextFault::lateValue) reg(0x404154)=0x31415926;
            if (f==ContextFault::idleStuck || (f==ContextFault::delayed && m.idles==1)) value=1;
            if (f==ContextFault::atEnd && m.restores) ++fe[0xb00/4];
            if (f==ContextFault::lateReply && m.restores) d.time+=2000000;
        }
        if (key==0x404154 && f==ContextFault::badTimeout) value=UINT32_MAX;
        if (key==0x400700 && m.wait) {
            ++m.waits;
            if (f==ContextFault::bundleStuck || f==ContextFault::delayed) value=4;
            if (f==ContextFault::duringWait) d.time+=2000000;
            if (f==ContextFault::otherContext) ++fe[0xb00/4];
            m.wait=false;
        } else if (key==0x400700 && f==ContextFault::bundleStuck && m.waits) value=4;
    }
    return d.event();
}

static void resetPages() {
    std::memset(bar,0,sizeof(bar));
    reg(0x200)=0x1000;
    reg(0x404154)=0x5555;
    reg(0x419a3c)=0x8af7;
}
static void compareBound(const graph::Input &in) {
    const auto &m=model;
    assert(m.restores==1 && m.clears==1 && m.waits==960 &&
           m.saved==(m.fault==ContextFault::lateValue ? 0x31415926 : 0x1800) &&
           reg(0x404154)==m.saved && m.idles==(m.fault==ContextFault::delayed ? 8u : 7u));
    graph::PatchPage patch;
    graph::Workspace w{};
    const auto &topology=in.routing->image.topology;
    assert(graph::workspace(topology,imageBytes,w) && graph::encode(topology,w.buffers,patch));
    bound::Sequence expected;
    assert(expected.start({&tables,&program,in.routing,&patch,1,imageBytes,m.saved}));
    resetPages();
    unsigned n=0,compute=0;
    bound::Op op{};
    while (expected.next(op)) {
        using Kind=bound::Kind;
        if (op.kind==Kind::idle || op.kind==Kind::waitClear || op.kind==Kind::mcGate) continue;
        uint32_t value=op.value;
        if (op.kind==Kind::modify) value|=reg(op.key)&~op.mask;
        if (op.kind==Kind::saveAndClear) value=0;
        assert(n<m.stores && m.trace[2*n]==op.key && m.trace[2*n+1]==value);
        compute+=op.key==0x404488 && (value&0xffff)==0xc1c0;
        reg(op.key)=value;
        ++n;
    }
    assert(compute==8 && n==m.stores);
}

// Exercise the actual training-channel builder with the saved image, not
// another fixture standing in for the output of the context worker.
static void checkHandoff(const frame::Arena &arena,const graph::Input &in) {
    const frame::Grant usable{1,5,{high,64*1024*1024-sizeof(Mirror)},64,1,1,0};
    assert(arena.contains(usable,in));
    auto changed=in;
    changed.maps.training[0]+=0x100000;
    assert(!arena.contains(usable,changed));
    changed.maps.training[0]=changed.maps.fifoIOVA;
    assert(!arena.contains(usable,changed));
    changed=in;
    changed.reservation.offset+=4096;
    assert(!arena.contains(usable,changed));
    static chan::Image base;
    static graph::Overlay overlay;
    std::vector<uint8_t> mirror(in.reservation.bytes);
    assert(graph::compose(in,base,overlay,mirror.data(),mirror.size()));
    const auto valid=[&] {
        return graph::inspect(in,base,overlay,mirror.data(),mirror.size());
    };
    assert(valid());
    overlay.instance[0x210]^=4;
    assert(!valid());
    overlay.instance[0x210]^=4;
    mirror.front()^=1;
    assert(!valid());
    mirror.front()^=1;
    mirror.back()^=1;
    assert(!valid());
    mirror.back()^=1;
    assert(valid());
}

static unsigned runBound(const Components &c,ContextFault fault,unsigned cut=0) {
    Trial<> t(c);
    assert(t.run(c,true));
    const auto worker=std::make_unique<BoundWindow<Bus>>(t.driver,t.host);
    auto &g=*worker;
    auto &d=t.host.d;
    txn={};
    std::memset(&model,0,sizeof(model));
    model.fault=fault;
    resetPages();
    if (cut) {
        d.cut=cut;
        if (cut&1) d.cancelTarget=&t.engine;
        d.nested=cut&2;
    }
    const bool result=runGraphics(g,GrFault::none,true);
    if (fault==ContextFault::badProgram) --program.events[600].value;
    if (fault==ContextFault::movedPlan) {
        auto &original=program.events[prog::contextBegin+64];
        original.value^=0x12340000;
        assert(model.stores<=64 || (model.trace[128]==original.offset && model.trace[129]==original.value));
    }
    const bool expected=fault<=ContextFault::lateValue && !cut;
    if (expected!=result)
        std::fprintf(stderr,"bound case %u: cut=%u state=%u phase=%u words=%u stores=%u idles=%u waits=%u\n",
                     unsigned(fault),cut,unsigned(g.state()),txn.phase,model.words,model.stores,model.idles,model.waits);
    assert(result==expected);
    if (result) {
        assert(txn.phase==3 && txn.n==24 && t.driver.space().channelArena());
        compareBound(*g.channel());
        checkHandoff(*t.driver.space().channelArena(),*g.channel());
        t.engine.cancel();
    } else {
        assert(!g.channel() && !t.driver.space().channelArena());
        if (cut) assert(d.calls==cut && d.failed);
        else {
            assert(txn.n==20 && txn.phase==1);
            if (fault<=ContextFault::powerOff) assert(!model.stores);
        }
    }
    const unsigned count=d.calls;
    assert(!g.step(backing) && d.calls==count);
    t.stopped();
    return count;
}

static void verifyBound(const Components &c) {
    auto calls=runBound(c,ContextFault::none);
    const auto stores=model.stores,words=model.words,begin=model.at;
    unsigned cuts=0;
    for (unsigned cut=begin+1;cut<=calls;cut+=113) {
        runBound(c,ContextFault::none,cut);
        ++cuts;
    }
    for (unsigned i=1;i<=unsigned(ContextFault::movedPlan);++i)
        runBound(c,ContextFault(i));
    std::printf("Bound window: %u stores, %u register operations, 8 compute methods, %u interruptions, "
                "%u faults, delayed and changed timeout replies. RAM only.\n",
                stores,words,cuts,unsigned(ContextFault::movedPlan)-2);
}
}
