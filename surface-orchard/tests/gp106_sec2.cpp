#include "../gpu/gp106/Sec2Exchange.hpp"
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include <cstring>

using namespace orchard::firmware;
using namespace orchard::firmware::sec2boot;

#ifdef ORCHARD_REGION_REFERENCE
extern "C" bool nvdriver_region(uint32_t low,uint32_t high,uint64_t first,uint64_t end);
#endif

#ifdef ORCHARD_SEC2_REFERENCE
extern "C" {
bool oracleRoom(uint32_t base, uint32_t size, uint32_t head, uint32_t tail, bool *wrap);
void oracleRegion(uint32_t start, uint32_t end, uint64_t *a, uint64_t *b);
void oracleCommand(uint8_t id, uint8_t seq, uint8_t *bytes);
bool oracleRead(uint32_t base, uint32_t head, uint32_t tail, uint32_t *address);
void oracleQueues(const uint8_t *init, uint32_t *out);
}
#endif

static constexpr uint32_t emem = 0x1000000;
static constexpr Stamp start{25, 500};
static constexpr BootReport load{300,0,true};
static constexpr BankPlacement region{0xfffc0000,0x80000,0x200000000};
static constexpr uint32_t low=0x1000002, high=0x1000203;
static constexpr Window memory{emem, 0x4000};
static constexpr uint32_t cmd=emem+0x200, msg=emem+0x400;

static void write(uint8_t *p, uint32_t v) {
    for (unsigned i=0; i<4; ++i) p[i]=uint8_t(v>>(8*i));
}

struct Init {
    uint8_t data[32]{};
    explicit Init(bool reverse=false, uint32_t base=emem) {
        data[0]=1;
        data[1]=32;
        data[5]=2;
        for (unsigned i=0; i<2; ++i) {
            uint8_t *q=data+8+8*(i^reverse);
            write(q, base+0x200+0x200*i);
            q[5]=1; // 256 bytes per queue.
            q[7]=i;
        }
    }
    Bytes bytes() const { return {data,sizeof(data)}; }
};

static void regions() {
#ifdef ORCHARD_REGION_REFERENCE
    unsigned accepted=0,diverged=0,misclassified=0;
#endif
    constexpr uint64_t stop=UINT64_C(1)<<40;
    assert(reportMatches(load,false) && !reportMatches(load,true));
    assert(reportMatches({1999999,0x1d,true},true));
    assert(!reportMatches({2000000,0,true},false) && !reportMatches({1,0,false},false));
    assert(!reportMatches({0,0xcafebeef,true},false));
    for (uint64_t base : {UINT64_C(0x40000),region.shadowStart,stop-0xc0000}) {
        BankPlacement r{base,0x80000,stop};
        uint32_t a=(base+0x40000)>>8, b=(base+0x60000)>>8;
        assert(regionMatches(r,a,b) && !regionMatches(r,a,b+0x200));
        for (uint32_t bit=0;bit<32;++bit) {
            uint32_t mask=uint32_t(1)<<bit;
            assert(regionMatches(r,a^mask,b)==(bit<4));
            assert(regionMatches(r,a,b^mask)==(bit<4));
        }
#ifdef ORCHARD_SEC2_REFERENCE
        uint64_t first, limit;
        oracleRegion(a|2,b|3,&first,&limit);
        assert(first==base+0x40000 && limit==base+0x80000);
#ifdef ORCHARD_REGION_REFERENCE
        for (unsigned offsets=0;offsets<65536;++offsets) {
            const unsigned left=a|(offsets>>8),right=b|(offsets&255);
            oracleRegion(left,right,&first,&limit);
            assert(first==base+0x40000 && limit==base+0x80000);
            const bool agree=nvdriver_region(left,right,first,limit);
            assert(agree==!(offsets&0xf0f0));
            if (agree) ++accepted;
            else ++diverged;
            if (regionMatches(r,left,right)!=agree) ++misclassified;
        }
#endif
#endif
    }
#ifdef ORCHARD_REGION_REFERENCE
    std::fprintf(stderr,"GP106 ranges: %u agreements, %u ambiguous, %u misclassified. Host only.\n",
                 accepted,diverged,misclassified);
    assert(accepted==768 && diverged==195840 && !misclassified);
#endif
    assert(!regionMatches({stop-0x80000,0x80000,stop},0xfffffc02,0xfffffe03));
}

static void queues() {
    for (bool reverse : {false,true}) for (unsigned base : {0u,emem}) {
        Init init(reverse,base);
        Queues q{};
        assert(parseQueues(init.bytes(),{base,0x500},q));
        assert(q.command.base==base+512 && q.message.end==base+1280);
#ifdef ORCHARD_SEC2_REFERENCE
        uint32_t result[6]{};
        oracleQueues(init.data,result);
        assert(result[0]==q.command.index && result[1]==q.command.base && result[2]==256);
        assert(result[3]==q.message.index && result[4]==q.message.base && result[5]==256);
#endif
    }
    Init init;
    auto reject=[](Bytes bytes, Window w=memory) {
        Queues result{{1,2,3},{4,5,6}};
        assert(!parseQueues(bytes,w,result));
        assert(result.command.base==1 && result.message.index==6);
    };
    for (size_t len=0;len<32;++len) reject({init.data,len});
    reject({nullptr,32}); reject({init.data,33});
    reject(init.bytes(),{emem,0x4fc}); reject(init.bytes(),{0,65540});
    for (unsigned at : {0u,1u,4u,5u,14u,15u,22u,23u}) {
        Init bad=init; bad.data[at]^=1;
        reject(bad.bytes());
    }
    for (unsigned offset : {8u,16u}) {
        for (uint32_t addr : {emem-4,cmd+1,msg+2,emem+0x4000,UINT32_MAX}) {
            Init bad=init; write(bad.data+offset,addr); reject(bad.bytes());
        }
        Init bad=init;
        bad.data[offset+5]=0;
        reject(bad.bytes());
        bad.data[offset+4]=39;
        reject(bad.bytes());
    }
    write(init.data+16,cmd+252);
    reject(init.bytes());
}

static void cursors() {
    unsigned cases=0;
    for (unsigned span : {40u,44u,64u,128u,256u,512u,1024u}) {
        const Queue q{cmd,cmd+span,0};
        for (unsigned a=0;a<span;a+=4) for (unsigned b=0;b<span;b+=4) {
            const Cursor c{cmd+a,cmd+b};
            uint32_t slot=UINT32_MAX;
            bool wrap=false;
            bool ok=reservation(q,c,slot,wrap);
#ifdef ORCHARD_SEC2_REFERENCE
            bool expected=false;
            assert(oracleRoom(cmd,span,c.head,c.tail,&expected)==ok);
            if (ok) assert(wrap==expected);
#endif
            if (ok) {
                assert(slot==(wrap ? q.base : c.head) && slot+20<=q.end);
                if (slot<c.tail) assert(slot+16<c.tail);
            } else assert(slot==UINT32_MAX && !wrap);
            Delivery d{};
            bool have=delivery(q,c,d);
            assert(have==(a==(a<b ? 16 : b+16)));
#ifdef ORCHARD_SEC2_REFERENCE
            uint32_t address=0;
            if (have) {
                assert(oracleRead(cmd,c.head,c.tail,&address));
                assert(address==d.address && d.nextTail==c.head);
            }
#endif
            ++cases;
        }
        for (uint32_t wrong : {cmd-4,cmd+1,q.end+4,UINT32_MAX}) {
            uint32_t x=0; bool w=false;
            Delivery d{};
            assert(!reservation(q,{wrong,cmd},x,w));
            assert(!reservation(q,{cmd,wrong},x,w));
            assert(!delivery(q,{wrong,cmd},d) && !delivery(q,{cmd,wrong},d));
        }
    }
    std::printf("Checked %u command and reply cursor pairs.\n",cases);
}

static void begin(Exchange &x, uint64_t generation=start.generation) {
    Init init(generation&1);
    assert(x.begin({generation,start.us},load,region,low,high,init.bytes(),memory));
    assert(x.state()==Exchange::State::ready);
}

static void command(const Submission &s, uint8_t target, uint8_t seq) {
    uint8_t expected[16]={8,16,3,seq};
    expected[12]=target;
    assert(!std::memcmp(s.command,expected,16));
#ifdef ORCHARD_SEC2_REFERENCE
    oracleCommand(target,seq,expected);
    assert(!std::memcmp(s.command,expected,16));
#endif
}

static void sequences() {
    for (uint64_t generation=1; generation<=8; ++generation) for (unsigned a=0;a<256;a+=4)
        for (unsigned b=0;b<=256;b+=4) {
            Exchange x;
            begin(x,generation);
            Stamp now{generation,start.us};
            unsigned head=cmd+a, tail=msg+b;
            for (unsigned i=0;i<2;++i) {
                Submission s{};
                assert(x.stage(now,{head,head},{tail,tail},s));
                const uint8_t seq=2*(generation%8)+i;
                command(s,2+i,seq);
                assert(s.rewind==(head+20>cmd+256));
                if (s.rewind) assert((Bytes{s.marker,4}.is(0,0x400)));
                assert(s.nextHead==(s.rewind ? cmd : head)+16);
                head=s.nextHead;
                now.us+=Exchange::queueUs-1;
                assert(x.published(now,head));
                uint32_t address=tail+16<=msg+256 ? tail : msg;
                uint8_t reply[17]={0,8,16,0,seq};
                reply[13]=2+i;
                uint32_t next=0;
                now.us+=Exchange::replyUs-1;
                assert(x.response(now,{address+16,tail},address,{reply+1,16},next));
                assert(next==address+16 && x.state()==Exchange::State::consuming);
                assert(x.consumed(now,next));
                tail=next;
            }
            assert(x.state()==Exchange::State::complete);
        }
    std::puts("Checked 33280 serialized FECS/GPCCS exchanges, including command and reply wrap.");
}

static void waitForReply(Exchange &x) {
    begin(x);
    Submission s{};
    assert(x.stage(start,{cmd,cmd},{msg,msg},s) && x.published(start,cmd+16));
    assert(x.state()==Exchange::State::waiting);
}

static void invalid() {
    constexpr Stamp stale{start.generation+1,start.us};
    for (unsigned at : {0u,1u,3u,4u,8u,9u,10u,11u,12u,13u,14u,15u}) {
        for (unsigned bit=0;bit<8;++bit) {
            Exchange x;
            waitForReply(x);
            uint8_t reply[16]={8,16,0,2,0,0,0,0,0,0,0,0,2};
            reply[at]^=uint8_t(1u<<bit);
            uint32_t tail=0;
            assert(!x.response(start,{msg+16,msg},msg,{reply,16},tail));
            assert(x.state()==Exchange::State::failed && !tail);
        }
    }
    Submission s{};
    Exchange a,b,c,d,e,f,g,h,i,j,k;
    begin(a); assert(!a.tick({start.generation,start.us+Exchange::queueUs}));
    begin(b); assert(!b.tick({start.generation,start.us-1}));
    begin(c); assert(!c.stage(stale,{cmd,cmd},{msg,msg},s));
    begin(d); assert(!d.stage(start,{cmd+4,cmd},{msg,msg},s));
    begin(e); assert(!e.stage(start,{cmd,cmd},{msg+16,msg},s));
    begin(f); assert(f.stage(start,{cmd,cmd},{msg,msg},s));
    assert(!f.published(start,cmd+12));
    assert(!f.published(start,cmd+16));
    waitForReply(g); assert(!g.tick(stale));
    waitForReply(h); assert(!h.tick({start.generation,start.us+Exchange::replyUs}));
    uint8_t good[16]={8,16,0,2,0,0,0,0,0,0,0,0,2};
    uint32_t tail=0;
    assert(!h.response(start,{msg+16,msg},msg,{good,16},tail) && !tail);
    waitForReply(i); assert(!i.response(start,{msg+16,msg},msg+4,{good,16},tail) && !tail);
    waitForReply(j); assert(j.response(start,{msg+16,msg},msg,{good,16},tail));
    assert(!j.consumed(start,tail+4));
    waitForReply(k); k.cancel(); assert(!k.tick(start));
    Exchange l,m,n,o,p;
    waitForReply(l); assert(l.response(start,{msg+16,msg},msg,{good,16},tail));
    assert(l.consumed(start,tail) && !l.consumed(start,tail));
    Init init;
    assert(!m.begin(start,load,region,low+256,high,init.bytes(),memory));
    assert(!n.begin(start,{2000000,0,true},region,low,high,init.bytes(),memory));
    assert(!o.begin(start,load,region,low+0x10,high,init.bytes(),memory));
    assert(!p.begin(start,load,region,low,high+0x10,init.bytes(),memory));
    for (auto x : {&a,&b,&c,&d,&e,&f,&g,&h,&i,&j,&k,&l,&m,&n,&o,&p}) {
        assert(x->state()==Exchange::State::failed);
        assert(!x->begin(start,load,region,low,high,init.bytes(),memory));
    }
    std::puts("Rejected 96 reply mutations and 16 stale, timed out or inconsistent sequences.");
}

int main() {
    regions(); queues(); cursors(); sequences(); invalid();
}
