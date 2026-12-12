#include <assert.h>
#include <stdlib.h>
#include "../camera/core/oc_cio2.c"
#include <limits.h>

/* Run the real receiver on memory, without linking the IOKit hardware client. */
static uint32_t regs[65536/4];
static uint64_t usec, address=4096;
static unsigned allocations, failAt=UINT_MAX;
static bool master;
uint64_t oc_now_us(void) { return usec; }
void oc_sleep_us(uint64_t delay) {
    usec+=delay;
    if (master && !regs[CDMAC0(0)/4]) regs[CDMAC0(0)/4]=CDMAC0_DMA_HALTED;
}
int oc_bus_master(oc_dev *d,bool enable) {
    assert(d->reg[kOCRegionCIO2]==regs);
    master=enable;
#ifdef ORCHARD_FIXED_FRAME
    d->master=enable;
#endif
    return 0;
}
int oc_stop_cio2(oc_dev *d,bool *halted) {
    *halted=regs[CDMAC0(0)/4]==CDMAC0_DMA_HALTED;
    assert(*halted);
    return oc_bus_master(d,false);
}
int oc_dma_alloc(oc_dev *d,size_t count,oc_dma *b) {
    assert(d && !master && count && count<=2*1024*1024);
    if (allocations==failAt) return -1;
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
