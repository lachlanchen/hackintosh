#include "camera_receiver_fake.h"

// The C++ live driver sees only simulated registers and the real CIO2 descriptors.
uint32_t *live_regs(void) { return regs; }
bool live_released(void) { return !master && !allocations; }
void live_complete(oc_cio2 *c,unsigned step,size_t bytes) {
    assert(master && c->running && c->nbuf==8 && step<8);
    unsigned slot=(c->next_slot+step)%8;
    fbpt_entry *e=slot_entries(c,slot);
    assert(e[0].first.ctrl&FBPT_CTRL_VALID);
    e[1].second.num_of_bytes=(uint32_t)bytes;
    e[0].first.ctrl=0;
    regs[CDMAC0(0)/4]&=~CDMAC0_DMA_HALTED;
    usec+=41667;
}
