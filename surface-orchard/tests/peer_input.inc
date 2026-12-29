// SPDX-License-Identifier: GPL-2.0-only
// The real MLAN owner lends the frame only through this call. Mimic the
// consuming interface even when its return value is zero.
static unsigned inputFault,allocatedPackets,freedPackets,submittedPackets;
static const orchard_peer_frame_copy *inputFrame;
static void (*onCopy)();
static constexpr unsigned MBUF_DONTWAIT=5,IFF_UP=1;

#ifdef ORCHARD_PEER_PASS
extern "C" void peer_echo(const uint8_t *input,unsigned n,uint8_t *output);
#endif

mbuf_t MarvellW8897Controller::allocatePacket(unsigned n) {
    assert(!work.gate && n==inputFrame->count && !allocatedPackets);
    if (inputFault==1) return nullptr;
    ++allocatedPackets;
    auto packet=new TestMbuf;
    packet->n=n;
    return packet;
}

static int mbuf_copyback(mbuf_t b,unsigned start,unsigned n,const uint8_t *src,unsigned mode) {
    assert(!start && b && n==b->n && mode==MBUF_DONTWAIT && n<=sizeof(b->bytes));
    assert(src==inputFrame->bytes && src[12]==0x86 && src[13]==0xdd);
    if (inputFault==2) return 1;
    memcpy(b->bytes,src,n);
    onCopy();
    return 0;
}

void MarvellW8897Controller::freePacket(mbuf_t b) {
    assert(!work.gate && b && !freedPackets && !submittedPackets);
    ++freedPackets;
    delete b;
}

unsigned OrchardPeerPort::inputPacket(mbuf_t b,unsigned n,unsigned flags) {
    assert(b && n==b->n && !flags && !freedPackets && !submittedPackets && accepted && open);
#ifdef ORCHARD_PEER_REPLY
    assert(!busy && delivering);
    Turn response(*this);
    assert(response);
#else
    assert(busy);
#endif
    assert(b->bytes!=inputFrame->bytes && !memcmp(b->bytes,inputFrame->bytes,n));
    static const uint8_t mdns[]={0x33,0x33,0,0,0,251};
    assert(!memcmp(b->bytes,inputFault==16 ? mdns : peer->binding.local[1],6) && b->bytes[14]==0x60);
#ifdef ORCHARD_PEER_PASS
    if (inputFault==22) {
        // The stack is allowed to reply while the input frame is borrowed.
        TestMbuf reply;
        reply.n=n;
        assert(online(getIfnet()) && n<=sizeof(reply.bytes));
        peer_echo(b->bytes,n,reply.bytes);
        assert(peer->ops.output(peer->ops.host,peer->binding,&reply));
        memset(reply.bytes,0xcd,n);
    }
#endif
    ++submittedPackets;
    delete b;
    return inputFault==3 ? 0 : 1;
}

#include "PeerInput.inc"
