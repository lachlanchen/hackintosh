// SPDX-License-Identifier: MIT
namespace sec2fixture {
using namespace orchard::firmware;
using namespace orchard::firmware::sec2boot;
using State=QueueTransport::State;
constexpr uint32_t emem=1u<<24, cmd=0x100, msg=0x300;

static void store(uint8_t *p, uint32_t word) {
    for (unsigned i=0; i<4; ++i) p[i]=uint8_t(word>>(8*i));
}
static uint32_t load(const uint8_t *p) {
    uint32_t word=0;
    for (unsigned i=0; i<4; ++i) word|=uint32_t(p[i])<<(8*i);
    return word;
}

#ifdef ORCHARD_SEC2_PIO_REFERENCE
extern "C" void oraclePio(uint32_t address, const uint8_t *bytes, unsigned length,
                          bool write, uint32_t control, uint32_t mode, uint32_t data);
extern "C" void oracleCursor(uint32_t head, uint32_t tail, bool command);
#endif

// A firmware-side ring model. Only its own producer/consumer advances
// the message head/command tail, independent of the host's exchange.
struct Board final : QueuePort {
    Lease lease{{25,500},43,{0xfffc0000,0x80000,0x200000000},{300,0,true},
                0x1000002,0x1000203,{0,1024},{}};
    Stamp now=lease.authenticatedAt;
    uint8_t ram[1024]{};
    Cursor command{}, message{};
    uint32_t selected=0, mode=0, at=0, target=0, control=0, dataReg=0;
    unsigned operations=0, checks=0, commands=0, acks=0, markers=0, blocks=0;
    unsigned interrupt=0, revoke=0, change=0, timedOut=0;
    unsigned callbacks=0,stopAt=0;
    QueueTransport *cancelTarget=nullptr;
    bool recursive=false;
    bool after=false, immediate=false, overwrite=false;
    bool lost=false, frozen=false;
    bool isRead[256]{};

    Board(uint32_t base, unsigned offset, unsigned size, bool reverse=false) {
        lease.memory.base=base;
        lease.queues={{base+cmd,base+cmd+size,0},{base+msg,base+msg+size,0}};
        command.head=command.tail=base+cmd+offset;
        message={base+msg+32,base+msg};
        auto *init=ram+msg;
        init[0]=1;
        init[1]=32;
        init[5]=2;
        for (unsigned i=0; i<2; ++i) {
            auto *d=init+8+8*(i^reverse);
            store(d,base+(i ? msg : cmd));
            store(d+4,size);
            d[7]=uint8_t(i);
        }
#ifdef ORCHARD_SEC2_PIO_REFERENCE
        oracleCursor(uint32_t(Input::commandHead),uint32_t(Input::commandTail),true);
        oracleCursor(uint32_t(Input::messageHead),uint32_t(Input::messageTail),false);
#endif
    }
    void returning() {
        if (++callbacks!=stopAt) return;
        assert(cancelTarget);
        if (recursive) assert(!cancelTarget->step());
        else cancelTarget->cancel();
    }
    bool owned(const Lease &l, Stamp &result) override {
        assert(!lost);
        ++checks;
        if (checks==revoke) {
            lost=true;
            return false;
        }
        assert(l.ticket==lease.ticket && l.authenticatedAt.generation==lease.authenticatedAt.generation);
        result=now;
        if (!frozen) ++now.us;
        returning();
        return true;
    }
    bool start(Permit p) {
        assert(!lost);
        assert(p.generation==now.generation && p.ticket==lease.ticket);
        assert(p.earliestUs<=now.us);
        if (++operations==timedOut) now.us=p.beforeUs;
        if (now.us>=p.beforeUs || (interrupt==operations && !after)) {
            lost=true;
            return false;
        }
        return true;
    }
    bool finish() {
        if (operations==interrupt) lost=true;
        returning();
        return !lost;
    }
    void endBlock() {
        if (!mode) return;
        assert(at>selected);
#ifdef ORCHARD_SEC2_PIO_REFERENCE
        oraclePio(lease.memory.base+selected,ram+selected,at-selected,mode==(1u<<24),
                  control,mode|selected,dataReg);
#endif
        ++blocks;
        mode=0;
    }
    bool read(Permit permit,Input reg,uint32_t &value) override {
        if (!start(permit)) return false;
        if (operations<sizeof(isRead)) isRead[operations]=true;
        if (reg!=Input::data && reg!=Input::external) endBlock();
        switch (reg) {
        case Input::commandHead: value=command.head; break;
        case Input::commandTail: value=command.tail; break;
        case Input::messageHead: value=message.head; break;
        case Input::messageTail: value=message.tail; break;
        case Input::data:
        case Input::external:
            assert(mode==(1u<<25) && at<=sizeof(ram)-4);
            assert(uint32_t(reg)==(lease.memory.base ? 0xac4u : 0x1c4u));
            dataReg=uint32_t(reg);
            value=load(ram+at);
            at+=4;
            break;
        }
        if (change==operations) value^=1;
        return finish();
    }
    void respond() {
        assert(target && message.head==message.tail);
        const uint32_t base=lease.memory.base;
        uint32_t start=message.head;
        if (lease.queues.message.end-start<16) start=base+msg;
        uint8_t reply[16]{8,16,0,uint8_t(2*(now.generation%8)+commands-1)};
        reply[12]=uint8_t(target);
        std::memcpy(ram+(start-base),reply,16);
        message.head=start+16;
        target=0;
    }
    void publish(uint32_t next) {
        assert(!target && command.head==command.tail && message.head==message.tail && commands<2);
        uint32_t start=command.head;
        const uint32_t base=lease.memory.base;
        if (lease.queues.command.end-start<20) {
            assert(load(ram+(start-base))==0x400);
            ++markers;
            start=base+cmd;
        }
        assert(next==start+16 && next<lease.queues.command.end);
        uint8_t expected[16]{8,16,3,uint8_t(2*(now.generation%8)+commands)};
        target=expected[12]=uint8_t(2+commands);
        assert(!std::memcmp(expected,ram+(start-base),16));
        command.head=next;
        ++commands;
        if (immediate) {
            command.tail=next;
            respond();
        }
    }
    bool write(Permit permit, Output reg,uint32_t value) override {
        if (!start(permit)) return false;
        if (reg!=Output::data && reg!=Output::external) endBlock();
        switch (reg) {
        case Output::commandHead: publish(value); break;
        case Output::messageTail:
            assert(value==message.head && value!=message.tail);
            message.tail=value;
            ++acks;
            break;
        case Output::dataMode:
        case Output::externalMode:
            control=uint32_t(reg);
            assert(control==(lease.memory.base ? 0xac0u : 0x1c0u));
            mode=value&~0xffffu;
            assert(mode==(1u<<24) || mode==(1u<<25));
            selected=at=value&0xffff;
            assert(!(at%4) && at<sizeof(ram));
            break;
        case Output::data:
        case Output::external:
            assert(mode==(1u<<24) && at>=cmd && at+4<=lease.queues.command.end-lease.memory.base);
            dataReg=uint32_t(reg);
            assert(dataReg==(lease.memory.base ? 0xac4u : 0x1c4u));
            store(ram+at,value);
            if (overwrite && at==cmd) store(ram+(command.head-lease.memory.base),0);
            at+=4;
            break;
        }
        return finish();
    }
};
}
