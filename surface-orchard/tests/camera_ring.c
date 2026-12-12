#include "../camera/core/oc_cio2.c"
#include <assert.h>
#include "../camera/include/OrchardBarStrip.h"
int main(void)
{
    uint8_t table[4096]={0}, frames[6][32];
    uint64_t dummy=4096, scatter[6]={8192,12288,16384,20480,24576,28672};
    oc_cio2 c={0};
    c.nbuf=6; c.pages=1; c.lops=1; c.frame_bytes=32; c.fbpt.va=table; c.dummy_lop.pa=&dummy;
    for (unsigned i=0;i<c.nbuf;++i) {
        c.lop[i][0].pa=&scatter[i]; c.buf[i].va=frames[i];
        arm_slot(&c,i);
    }
    assert(!slot_entries(&c,6)[0].first.ctrl);
    for (unsigned pass=0;pass<12;++pass) {
        unsigned slot=pass%6;
        fbpt_entry *e=slot_entries(&c,slot);
        assert(e[0].lop_page_addr==scatter[slot]/4096);
        e[0].first.ctrl=0; e[1].second.num_of_bytes=32;
        oc_cio2_frame f;
        assert(oc_cio2_wait_frame(&c,&f,1)==1 && f.data==frames[slot] && f.slot==slot);
        oc_cio2_requeue(&c,&f);
        assert(e[0].first.ctrl&FBPT_CTRL_VALID);
        assert(!e[1].second.num_of_bytes);
    }
    fbpt_entry *e=slot_entries(&c,0);
    e[0].first.ctrl=0; e[1].second.num_of_bytes=31;
    oc_cio2_frame f;
    assert(oc_cio2_wait_frame(&c,&f,1)<0 && c.frames==12);
    e[1].second.num_of_bytes=33;
    assert(oc_cio2_wait_frame(&c,&f,1)<0 && c.frames==12);
    // Same ring geometry as the fixed OV5693 kernel trial.
    assert(oc_cio2_bpl(1296)==1664);
    c.frame_bytes=1664*972; c.nbuf=2; c.pages=(unsigned)((c.frame_bytes+4095)/4096);
    arm_slot(&c,0); arm_slot(&c,1);
    assert(c.pages==395 && e[1].second.num_of_pages==395);
    assert(e[1].second.last_page_available_bytes==(c.frame_bytes-1)%4096);
    assert(slot_entries(&c,0)[0].lop_page_addr!=slot_entries(&c,1)[0].lop_page_addr);
    e[0].first.ctrl=0; e[1].second.num_of_bytes=0;
    fbpt_entry *later=slot_entries(&c,1);
    later[1].second.num_of_bytes=(uint32_t)c.frame_bytes;
#ifdef ORCHARD_SCENE_WARMUP
    assert(inspect_burst(&c,&f)==-1); // two slots cannot provide a fourth frame
    c.nbuf=6;
    for (unsigned i=0;i<c.nbuf;++i) {
        arm_slot(&c,i);
        fbpt_entry *slot=slot_entries(&c,i);
        slot[1].second.num_of_bytes=(uint32_t)c.frame_bytes;
    }
    // Empty and short startup slots never count. A busy slot can already have a byte count.
    for (unsigned i=0;i<5;++i) slot_entries(&c,i)[0].first.ctrl=0;
    e[1].second.num_of_bytes=0;
    later[1].second.num_of_bytes--;
    for (int i=0;i<12;++i) assert(inspect_burst(&c,&f)==0);
    slot_entries(&c,5)[0].first.ctrl=0;
    assert(inspect_burst(&c,&f)==1 && f.slot==5 && f.data==frames[5]);
    e[1].second.num_of_bytes=later[1].second.num_of_bytes=(uint32_t)c.frame_bytes;
    assert(inspect_burst(&c,&f)==1 && f.slot==3 && f.data==frames[3]);
    slot_entries(&c,5)[1].second.num_of_bytes++;
    assert(inspect_burst(&c,&f)==-1); // reject oversized completions even after a valid choice
    slot_entries(&c,5)[1].second.num_of_bytes--;
#else
    assert(inspect_burst(&c,&f)==0); // still hardware-owned
    later[0].first.ctrl=0;
    assert(inspect_burst(&c,&f)==1 && f.slot==1 && f.data==frames[1]);
#endif
    e[1].second.num_of_bytes=(uint32_t)c.frame_bytes+1;
    assert(inspect_burst(&c,&f)==-1);
#ifdef ORCHARD_VIDEO_BURST
    oc_cio2_frame group[OCFrontCount]={0};
    unsigned used=0;
    c.nbuf=OC_CIO2_MAX_BUFS;
    for (unsigned i=0;i<c.nbuf;++i) {
        fbpt_entry *s=slot_entries(&c,i);
        s[0].first.ctrl=i<5 ? 0 : FBPT_CTRL_VALID;
        s[1].second.num_of_bytes=i==1 ? 0 : (uint32_t)c.frame_bytes;
    }
    for (unsigned i=1;i<=20;++i) assert(inspect_video(&c,group,&used,i)==0);
    assert(used==1 && group[0].slot==4);
    for (unsigned i=5;i<c.nbuf;++i) slot_entries(&c,i)[0].first.ctrl=0;
    assert(inspect_video(&c,group,&used,21)==0 && used==2);
    assert(inspect_video(&c,group,&used,21)==0 && used==2);
    assert(inspect_video(&c,group,&used,22)==0 && used==3);
    assert(inspect_video(&c,group,&used,23)==1 && used==4);
    for (unsigned i=0;i<4;++i) assert(group[i].slot==i+4 && group[i].bytes==c.frame_bytes);
    slot_entries(&c,6)[1].second.num_of_bytes++;
    assert(inspect_video(&c,group,&used,24)==-1);
#endif
    uint8_t raw[128*24]={0}, strip[OC_BAR_COLUMNS*3];
    assert(!oc_bar_strip(raw,sizeof(raw),96,24,128,strip));
    for (unsigned y=0;y<24;y++) for (unsigned x=48;x<96;x++) {
        unsigned off=y*128+(x/25)*32, bit=(x%25)*10;
        for (unsigned k=0;k<10;k++) raw[off+(bit+k)/8]|=1u<<((bit+k)%8);
    }
    assert(oc_bar_strip(raw,sizeof(raw),96,24,128,strip));
    for (unsigned x=0;x<48;x++) for (unsigned k=0;k<3;k++) assert(strip[3*x+k]==(x<24?0:255));
    assert(!oc_bar_strip(raw,sizeof(raw)-1,96,24,128,strip));
}
