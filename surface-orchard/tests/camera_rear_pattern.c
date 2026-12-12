#include <assert.h>
#include <stdlib.h>
#include "../camera/core/oc_cio2.c"
#include "RearPattern.h"

/* Run the real receiver on memory, without linking the IOKit hardware client. */
static uint32_t regs[65536/4];
static uint64_t usec, address=4096;
static unsigned allocations;
static bool master;
uint64_t oc_now_us(void) { return usec; }
void oc_sleep_us(uint64_t delay) {
    usec+=delay;
    if (master && !regs[CDMAC0(0)/4]) regs[CDMAC0(0)/4]=CDMAC0_DMA_HALTED;
}
int oc_bus_master(oc_dev *d,bool enable) {
    assert(d->reg[kOCRegionCIO2]==regs);
    master=enable;
    return 0;
}
int oc_stop_cio2(oc_dev *d,bool *halted) {
    *halted=regs[CDMAC0(0)/4]==CDMAC0_DMA_HALTED;
    assert(*halted);
    return oc_bus_master(d,false);
}
int oc_dma_alloc(oc_dev *d,size_t count,oc_dma *b) {
    assert(d && !master && count && count<=2*1024*1024);
    b->bytes=count;
    b->pages=(unsigned)((count+4095)/4096);
    b->va=calloc(b->pages,4096);
    b->pa=calloc(b->pages,sizeof(*b->pa));
    assert(b->va && b->pa);
    for (unsigned i=0;i<b->pages;++i) { b->pa[i]=address; address+=4096; }
    b->valid=true;
    allocations++;
    return 0;
}
int oc_dma_free(oc_dev *d,oc_dma *b) {
    assert(d && !master);
    if (b->valid) { free(b->va); free(b->pa); allocations--; *b=(oc_dma){0}; }
    return 0;
}
int oc_cfg_read(oc_dev *d,uint32_t off,uint32_t w,uint32_t *v) {
    (void)d; (void)off; (void)w; (void)v; abort();
}
int oc_cfg_write(oc_dev *d,uint32_t off,uint32_t w,uint32_t v) {
    (void)d; (void)off; (void)w; (void)v; abort();
}
int oc_mem_enable(oc_dev *d,bool enable) { (void)d; (void)enable; abort(); }

static void pattern(uint8_t *pixels,bool reverse) {
    memset(pixels,0,1024*600);
    for (unsigned y=0;y<600;++y) for (unsigned x=0;x<800;++x) {
        unsigned colour=reverse ? x/100 : 7-x/100;
        unsigned channel=(y&1)+(x&1);
        if (!(colour&(1u<<channel))) continue;
        unsigned base=y*1024+x/25*32;
        for (unsigned k=10*(x%25);k<10*(x%25)+10;++k)
            pixels[base+k/8]|=1u<<(k%8);
    }
}

int main(void) {
    oc_dev d={0};
    d.reg[kOCRegionCIO2]=regs;
    oc_cio2 ring;
    assert(!oc_rear_prepare(&ring,&d));
    assert(ring.bpl==1024 && ring.frame_bytes==614400 && ring.pages==150);
    assert(!oc_cio2_start(&ring) && master && regs[CSIRX_ENABLE/4]==1);
    assert(regs[CSIRX_NOF_ENABLED_LANES/4]==4 && regs[CSIRX_DLY_CNT_SETTLE(3)/4]);
    assert(!regs[(PIPE_BASE(1)+CSIRX_ENABLE)/4] && !regs[(PIPE_BASE(2)+CSIRX_ENABLE)/4]);
    oc_cio2_frame frame={0};
    for (unsigned i=0;i<4;++i) {
        fbpt_entry *e=slot_entries(&ring,i);
        e[0].first.ctrl=0;
        e[1].second.num_of_bytes=614400;
    }
    fbpt_entry *e=slot_entries(&ring,3);
    e[1].second.num_of_bytes--;
    assert(oc_cio2_wait_burst(&ring,&frame,3)==0);
    e[1].second.num_of_bytes++;
    assert(oc_cio2_wait_burst(&ring,&frame,3)==1 && frame.slot==3);
    pattern(ring.buf[3].va,false);
    assert(!oc_rear_bars(&ring,&frame));
    oc_cio2_stop(&ring);
    assert(!master && !regs[CSIRX_ENABLE/4] && oc_rear_bars(&ring,&frame));
    frame.bytes--;
    assert(!oc_rear_bars(&ring,&frame));
    frame.bytes++;
    ring.buf[3].va[24*1024+25]=0;
    assert(!oc_rear_bars(&ring,&frame));
    pattern(ring.buf[3].va,true);
    assert(oc_rear_bars(&ring,&frame));
    memset(ring.buf[3].va,0,614400);
    assert(!oc_rear_bars(&ring,&frame));
    oc_cio2_release(&ring);
    assert(allocations==0);
    puts("Rear four-lane receiver and RAW10 colour bars passed (simulated only).");
}
