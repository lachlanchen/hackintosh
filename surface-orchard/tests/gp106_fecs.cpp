// SPDX-License-Identifier: MIT
#include "../gpu/gp106/FecsExchange.hpp"
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace orchard::pascal;
using namespace orchard::pascal::gr;
using namespace orchard::pascal::gr::fecs;
using orchard::firmware::sec2boot::Exchange;
using orchard::firmware::Bytes;
using State = Session::State;

#ifdef ORCHARD_GR_ORACLE
extern "C" int reference_fecs(uint64_t,uint64_t,uint32_t,uint32_t,uint32_t,uint64_t *,uint32_t *);
#endif

constexpr Stamp now{15,900};
constexpr orchard::firmware::BankPlacement bank{0xfffc0000,0x80000,6ULL<<30};
constexpr unsigned image = 0x31804;
static unsigned rejected, passed;

#ifdef ORCHARD_QUEUE_TEST
#include "gp106_engine_fixture.hpp"
namespace fb=orchard::pascal::frame;
void stagedQueue(Input, Input, channel::Image &, Overlay &, uint8_t *, size_t, bool,
                 const fb::Arena &,fb::Grant);
#endif

static void boot(Exchange &x,orchard::firmware::BankPlacement target=bank) {
    uint8_t init[32]={1,32,0,0,0,2};
    init[9]=2; init[13]=1;
    init[17]=4; init[21]=1; init[23]=1;
    // Simulated WPR readback only. Keep the original crossing-4-GiB
    // values as an independent check of the generated fields.
    const uint32_t start=uint32_t((target.shadowStart+0x40000)>>8)|2;
    const uint32_t last=uint32_t((target.shadowStart+0x60000)>>8)|3;
    if (target.shadowStart==bank.shadowStart) assert(start==0x1000002 && last==0x1000203);
    else assert(!orchard::firmware::sec2boot::regionMatches(target,0x1000002,0x1000203));
    assert(x.begin(now,{1,0,true},target,start,last,{init,sizeof(init)},{0,0x4000}));
    unsigned cmd=0x200, msg=0x400;
    for (unsigned i=0; i<2; ++i) {
        orchard::firmware::sec2boot::Submission s{};
        assert(x.stage(now,{cmd,cmd},{msg,msg},s));
        cmd+=16;
        assert(x.published(now,cmd));
        uint8_t reply[16]={8,16,0,s.command[3]};
        reply[12]=2+i;
        uint32_t next=0;
        assert(x.response(now,{msg+16,msg},msg,{reply,16},next));
        msg+=16;
        assert(next==msg && x.consumed(now,next));
    }
    assert(x.state()==Exchange::State::complete);
}

static Storage storage(unsigned n) {
    return {{bank.memoryLimit,0x100000,0x400000,4096,47,7,1},
            {0x20000000,reserved+((n+page-1)&~(page-1))},0x140000000ULL};
}

static void started(Session &s,orchard::firmware::BankPlacement target=bank) {
    Exchange x;
    boot(x,target);
    assert(s.start(now,x,0) && x.state()==Exchange::State::claimed);
    assert(s.observe(now,0,0) && s.state()==State::starting);
    assert(s.observe(now,0,1) && s.state()==State::ready);
}

static void send(Session &s, unsigned i, const uint32_t *trace=nullptr) {
    Request q;
    assert(s.request(q) && q.ordinal==i);
    if (trace) {
        const auto *p=trace+3*(i-1);
        assert(q.clearMask==p[0] && q.argument==p[1] && q.method==p[2]);
    }
    assert(s.published(now,q,~q.clearMask));
    if (i>1) assert(s.observe(now,i,0) && s.state()==State::pending);
}

static void sized(Session &s, unsigned n=image, const uint32_t *trace=nullptr,
                  orchard::firmware::BankPlacement target=bank) {
    started(s,target);
    Sizes sizes{};
    assert(!s.sizes(sizes));
    send(s,1,trace);
    for (unsigned i=2;i<=4;++i) {
        send(s,i,trace);
        assert(s.observe(now,i,i==2?n:i==3?0x3000:0x2800));
    }
    assert(s.state()==State::sized && s.sizes(sizes));
    assert(sizes.context==n && sizes.zcull==0x3000 && sizes.perfmon==0x2800);
}

static void saved(Session &s, Storage a, unsigned n=image) {
    uint32_t trace[18]={UINT32_MAX,0x7fffffff,0x21, UINT32_MAX,0,0x10,
                        UINT32_MAX,0,0x16, UINT32_MAX,0,0x25,
                        0x30,0,3, 3,0,9};
    trace[13]=trace[16]=0x80000000|uint32_t(a.slots.instanceVram>>12);
    uint64_t pointer=(a.scratchVA+reserved)|4;
#ifdef ORCHARD_GR_ORACLE
    assert(reference_fecs(a.slots.instanceVram,a.scratchVA,n,0x10,1,&pointer,trace)==0);
#endif
    sized(s,n,trace);
    Binding b{};
    assert(s.prepare(now,a,b) && b.pointer==pointer && b.instance==trace[13]);
    send(s,5,trace);
    assert(s.observe(now,5,0x11) && s.state()==State::bound);
    assert(s.generated(now,b));
    send(s,6,trace);
    assert(s.observe(now,6,0x11) && s.state()==State::saved);
}

static void reject(Session &s, bool outcome) {
    Request q{};
    Sizes sizes{};
    assert(!outcome && s.state()==State::failed);
    assert(!s.request(q) && !s.sizes(sizes) && !s.tick(now));
    ++rejected;
}

static void firmwareFaults() {
    for (Stamp t : {Stamp{14,now.us},Stamp{15,now.us-1},Stamp{15,now.us+Exchange::replyUs}}) {
        Exchange x;
        boot(x);
        Session s;
        reject(s,s.start(t,x,0));
    }
    Session a,b,c,d;
    Exchange x,y,z;
    reject(a,a.start(now,x,0));
    boot(y);
    reject(b,b.start(now,y,1));
    boot(z);
    assert(c.start(now,z,0));
    reject(d,d.start(now,z,0));
    reject(c,c.observe(now,0,3));
}

static void until(Session &s, unsigned ordinal) {
    started(s);
    if (ordinal==1) return;
    send(s,1);
    for (unsigned i=2; i<=4; ++i) {
        if (ordinal==i) return;
        send(s,i);
        assert(s.observe(now,i,i==2?image:page));
    }
    Binding b{};
    assert(s.prepare(now,storage(image),b));
    if (ordinal==5) return;
    send(s,5);
    assert(s.observe(now,5,0x10) && s.generated(now,b));
}

static void protocolFaults() {
    for (unsigned i=1;i<=6;++i) {
        for (unsigned field=0;field<4;++field) for (unsigned bit=0;bit<32;++bit) {
            Session s;
            until(s,i);
            Request q;
            assert(s.request(q));
            uint32_t *fields[]={&q.ordinal,&q.clearMask,&q.argument,&q.method};
            *fields[field]^=1u<<bit;
            reject(s,s.published(now,q,0));
        }
        Session stale;
        until(stale,i);
        Request q;
        assert(stale.request(q));
        reject(stale,stale.published(now,q,q.clearMask));
        if (i==1) continue;
        Session a,b;
        until(a,i);
        send(a,i);
        reject(a,a.observe(now,i-1,0));
        until(b,i);
        send(b,i);
        reject(b,b.published(now,q,0));
        for (Stamp t : {Stamp{15,now.us-1},Stamp{15,now.us+Session::timeoutUs},Stamp{16,now.us}}) {
            Session s;
            until(s,i);
            send(s,i);
            reject(s,s.observe(t,i,0));
        }
    }
}

static void statusCodes() {
    for (unsigned i=2;i<=4;++i) {
        for (uint32_t v : {1u, maxContext+4, UINT32_MAX, page-2, page+1, i==2?page-4:2u}) {
            Session s;
            until(s,i);
            send(s,i);
            reject(s,s.observe(now,i,v));
        }
    }
    for (unsigned i : {5u,6u}) for (unsigned bits=0; bits<=255; ++bits) {
        Session s;
        until(s,i);
        send(s,i);
        bool ok=s.observe(now,i,bits);
        const unsigned status = (bits>>(i==5?4:0))&3;
        if (status>1) reject(s,ok);
        else if (status==0) {
            assert(ok && s.state()==State::pending);
            reject(s,s.tick({15,now.us+Session::timeoutUs}));
        } else assert(ok && s.state()==(i==5?State::bound:State::saved));
#ifdef ORCHARD_GR_ORACLE
        auto a=storage(image);
        uint64_t pointer;
        uint32_t trace[18];
        const int ret=reference_fecs(a.slots.instanceVram,a.scratchVA,image,
                                     i==5?bits:16,i==6?bits:1,&pointer,trace);
        assert(ret==(status==1?0:status==0?-ETIMEDOUT:-EIO));
#endif
    }
}

static unsigned unavailableStatus() {
    unsigned escaped=0, count=0;
    for (unsigned i:{5u,6u}) for (uint32_t prefix:{0xbad00000u,0xbadf0000u,0xdead0000u}) {
        Session pending;
        until(pending,i);
        Request q{};
        assert(pending.request(q));
        reject(pending,pending.published(now,q,prefix));
        for (uint32_t low:{0u,1u,0x10u,0x11u,0x20u,0x02u,0xffffu}) {
            Session s;
            until(s,i);
            send(s,i);
            // No bit pattern in a failed read is a bind/save acknowledgement.
            ++count;
            if (s.observe(now,i,prefix|low) || s.state()!=State::failed) ++escaped;
            else reject(s,false);
        }
    }
    std::printf("FECS: %u of %u unavailable status words accepted.\n",escaped,count);
    return escaped;
}

static void placements() {
    auto fail=[](Storage a) {
        Session s;
        sized(s);
        Binding b{81,17};
        reject(s,s.prepare(now,a,b));
        assert(b.pointer==81 && b.instance==17);
    };
    const auto a=storage(image);
    for (uint64_t address : std::vector<uint64_t>{
             0, 1, a.slots.instanceVram, a.slots.userdPoolVram-page, bank.shadowStart,
             bank.shadowStart+0x40000, a.slots.vramBytes-a.scratch.bytes+page, UINT64_MAX}) {
        auto b=a;
        b.scratch.offset=address;
        fail(b);
    }
    for (uint64_t va : std::vector<uint64_t>{
             0,1,vm::arena.gpuBase,vm::arena.gpuBase&~((1ULL<<29)-1),
             vaLimit-a.scratch.bytes+page,vaLimit,UINT64_MAX}) {
        auto b=a;
        b.scratchVA=va;
        fail(b);
    }
    auto b=a; b.slots.instanceVram=bank.shadowStart; fail(b);
    b=a; b.slots.userdPoolVram=bank.shadowStart-page; fail(b);
    b=a; b.slots.vramBytes+=page; fail(b);
    b=a; b.scratch.bytes-=4; fail(b);
    b=a; b.scratch.bytes+=page; fail(b);
    for (unsigned i=0; i<2; ++i) {
        Session s;
        sized(s);
        Binding ptr;
        assert(s.prepare(now,a,ptr));
        send(s,5);
        assert(s.observe(now,5,0x10));
        if (i) ++ptr.pointer; else ++ptr.instance;
        reject(s,s.generated(now,ptr));
    }
}

#ifdef ORCHARD_QUEUE_TEST
#include "gp106_probe.inc"
#include "gp106_frame.inc"
#endif

static void bridge(Storage a,unsigned n,bool faults) {
    static Routing route{};
#ifdef ORCHARD_QUEUE_TEST
    const bool upper=a.slots.instanceVram>=(1ULL<<32);
    const auto samples=sampleMemory(upper ? 0x40000307 : 0x307,faults);
    IOMapper system;
    IOMapper::gSystem=&system;
    fb::EngineFixture engine(samples);
    engine.check(true);
    route=engine.result;
    IOMapper::gSystem=nullptr;
#else
    route.first={now.generation,4,0x136000a1,5,{{0x409604,1},{0x502608,1},
                 {0x500c30,1},{0x500c34,0},{0x500c38,0}}};
    route.second=route.first;
    ++route.second.ordinal;
    assert(distribution(route.first,route.second,route.image));
#endif
    Workspace w;
    assert(workspace(route.image.topology,n,w));
    Input in{&route,now.generation,a.slots,{},2048,{0x70000000,w.bytes},{}};
    for (unsigned i=0; i<vm::pages; ++i) in.maps.training[i]=0x400000000ULL+i*page*13;
    in.maps.fifoIOVA=0x4f0000000ULL;
    std::vector<uint8_t> data(reserved+n+1,0), copy(n+1);
    for (unsigned i=0; i<n; ++i) data[1+reserved+i]=copy[1+i]=uint8_t(i*57);
    Bytes scratch{data.data()+1,reserved+n}, second{copy.data()+1,n};
    if (faults) {
        auto bad=[&](Input arg, Bytes first, Bytes other, uint64_t pointer=0) {
            Session s;
            saved(s,a,n);
            Input original=arg;
            reject(s,s.finish(now,pointer,first,other,arg));
            assert(arg.golden.data==original.golden.data && arg.golden.bytes==original.golden.bytes
                && arg.golden.discoveredBytes==original.golden.discoveredBytes);
        };
        for (uint64_t pos : {a.slots.instanceVram, a.slots.userdPoolVram, a.scratch.offset,
                             bank.shadowStart, bank.shadowStart+0x40000, a.slots.vramBytes-page}) {
            Input v=in;
            v.reservation.offset=pos;
            bad(v,scratch,second);
        }
        Input v=in; ++v.generation; bad(v,scratch,second);
        v=in; v.routing=nullptr; bad(v,scratch,second);
        v=in; ++v.slots.channel; bad(v,scratch,second);
        v=in; v.golden.bytes=1; bad(v,scratch,second);
        bad(in,scratch,second,4);
        bad(in,scratch,{scratch.p+reserved,n});
        bad(in,{scratch.p,scratch.size-4},second);
        bad(in,scratch,{second.p,n-1});
        bad(in,{nullptr,scratch.size},second);
        bad(in,scratch,{nullptr,n});
        for (unsigned i=0; i<n; ++i) {
            copy[i+1]^=1;
            bad(in,scratch,second);
            copy[i+1]^=1;
        }
        for (unsigned fill : {0u,255u}) {
            std::memset(data.data()+1+reserved+256,fill,n-256);
            std::memset(copy.data()+1+256,fill,n-256);
            bad(in,scratch,second);
        }
        for (unsigned i=256; i<n; ++i) data[1+reserved+i]=copy[1+i]=uint8_t(i*57);
    }
    Session s;
    saved(s,a,n);
    assert(s.finish(now,0,scratch,second,in) && s.state()==State::complete);
    assert(in.golden.data==second.p && in.golden.bytes==n && in.golden.discoveredBytes==n);
    static channel::Image base;
    static Overlay out;
    std::vector<uint8_t> memory(w.bytes);
    assert(compose(in,base,out,memory.data(),w.bytes));
    assert(inspect(in,base,out,memory.data(),w.bytes));
    assert(channel::trace(in.maps,in.tag,base));
#ifdef ORCHARD_QUEUE_TEST
    fb::Arena arena;
    fb::Grant grant{};
    const auto placed=frameBridge(arena,in,scratch,second,faults,samples,grant);
    stagedQueue(in,placed,base,out,memory.data(),memory.size(),faults,arena,grant);
    arena.invalidate();
#endif
    ++passed;
}

int main() {
    if (unavailableStatus()) return 1;
    firmwareFaults();
    protocolFaults();
    statusCodes();
    placements();
    // Another GP106M reported 0x87500, not a whole number of pages.
    // It is a test vector only; the live mailbox determines the size.
    for (unsigned n : {page,page+4,image,0x87500u,maxContext}) {
        auto a=storage(n);
        bridge(a,n,n==page);
        a.slots.instanceVram=bank.memoryLimit-page;
        a.scratchVA=vaLimit-a.scratch.bytes;
        a.scratch.offset=bank.shadowStart-a.scratch.bytes;
        bridge(a,n,false);
    }
    std::printf("FECS: %u saved-image workspace checks, 512 status bytes, %u faults rejected.\n",
                passed,rejected);
}
