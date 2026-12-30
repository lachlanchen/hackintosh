// SPDX-License-Identifier: MIT
// Independent bus model. No real MMIO or firmware execution.
bool Host::cacheIO(Page p,uint32_t offset,bool write,uint32_t &word) {
    assert(service && txn.phase==3 && d.unit==Unit::sec2);
    const unsigned error=ap.fault;
    auto &n=ap.sequence;
    if (p.words==fb) {
        assert(p.exact(0x100000) && !ap.active && ap.visible==2);
#ifdef ORCHARD_DEVICE_WINDOW
        assert(ap.finishes==(ap.scheduling ? 1u : 0u));
#else
        assert(!ap.finishes);
#endif
        if (n==0 || n==3) {
            assert(!write && offset==0xc80);
            if (error==49) { word=UINT32_MAX; return true; }
            if (error==50 && !n) { word=1u<<16; return true; }
            if (error==53 && n==3) { word=1u<<15; return true; }
            word=0x18000;
        } else {
            assert(write);
            if (n==1) {
                assert(offset==0xcb8 && word==((ap.root>>8)|2));
                if (error==51) return false;
            } else {
                assert(n==2 && offset==0xcbc && word==0x80000001);
                if (error==52) return false;
                if (error==54) ap.cancel->cancel();
            }
        }
        ++n;
        return true;
    }
    assert(p.words==ap.cache && p.exact(0x70000) && n<12);
    assert(offset==(n<4 ? 0u : n<8 ? 0x10u : 4u));
    assert(write==((n%4)==1));
    switch (n%4) {
    case 0:
        word=error==42 ? 2 : 0;
        break;
    case 1:
        assert(word==1);
        if (error==43) return false;
        if (error==44) d.time+=20000;
        if (error==55) ap.slot[2]=1;
        break;
    case 2:
        if (error==45) { word=3; return true; }
        if (error==46 && n==6) { word=4; return true; }
        if (error==47 && n==10) return false;
        word=2;
        break;
    case 3:
        if (error==48 && n==11 && ap.visible==1) { word=1; return true; }
        word=0;
        break;
    }
    ++n;
    return true;
}
