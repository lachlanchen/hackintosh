#include "camera_receiver_fake.h"

int main(void) {
    oc_dev dev={0};
    dev.reg[kOCRegionCIO2]=regs;
    oc_cio2 c;
    assert(oc_cio2_setup(&c,&dev,0,4,360000000,2560,1920,8)<0 && !allocations);
    assert(oc_cio2_setup(&c,&dev,1,2,419200000,2560,1922,8)<0 && !allocations);
    // Inject an allocation failure at each descriptor, image part and page list.
    for (failAt=0;failAt<51;++failAt) {
        assert(oc_cio2_setup(&c,&dev,1,2,419200000,2560,1920,8)<0);
        assert(!allocations && !master);
    }
    failAt=UINT_MAX;
    assert(!oc_cio2_setup(&c,&dev,1,2,419200000,2560,1920,8));
    assert(c.segmented && c.bpl==3328 && c.frame_bytes==6389760 && c.nbuf==8);
    assert(allocations==51 && c.pages==1560 && c.lops==2);
    for (unsigned b=0;b<c.nbuf;++b) {
        fbpt_entry *e=slot_entries(&c,b);
        assert(e[1].second.num_of_pages==1560 && e[1].second.last_page_available_bytes==4095);
        for (unsigned l=0;l<c.lops;++l) {
            assert(e[l].lop_page_addr==pfn(c.lop[b][l].pa[0]));
            uint32_t *entries=(uint32_t *)(void *)c.lop[b][l].va;
            for (unsigned j=0;j<1024;++j) {
                unsigned page=1024*l+j;
                uint64_t expected=c.dummy_page.pa[0];
                if (page<c.pages) {
                    const oc_dma *block=page<390 ? &c.buf[b] : &c.tail[b][page/390-1];
                    assert(block->valid && block->pages==390 && block->bytes==1597440);
                    expected=block->pa[page%390];
                }
                assert(entries[j]==pfn(expected));
            }
        }
    }
    assert(!oc_cio2_start(&c) && master);
    regs[CDMAC0(0)/4]&=~CDMAC0_DMA_HALTED;
    unsigned warmup=3;
    oc_cio2_frame f={0};
    for (unsigned i=0;i<4;++i) {
        fbpt_entry *e=slot_entries(&c,i);
        e[0].first.ctrl=0;
        e[1].second.num_of_bytes=(uint32_t)c.frame_bytes;
    }
    assert(oc_cio2_wait_frame(&c,&f,1)<0 && oc_cio2_wait_burst(&c,&f,1)<0);
    assert(oc_cio2_live(&c,&f,&warmup,5)==1 && f.slot==3 && f.bytes==6389760);
    oc_cio2_requeue(&c,&f);
    oc_cio2_release(&c);
    assert(!allocations && !master);
    assert(!oc_cio2_setup(&c,&dev,1,2,419200000,1280,960,8));
    assert(!c.segmented && c.lops==1 && c.frame_bytes==1597440);
    oc_cio2_release(&c);
    assert(!allocations);
    puts("Native ring: 12480 data pages, padding, single-part fallback and all 51 allocation failures passed.");
}
