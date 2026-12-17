// SPDX-License-Identifier: GPL-2.0-only
static void boundary_cases(void)
{
    const t_u64 base=3258000000ULL,limit=~(t_u64)0;
    unsigned cases=0;
    for (unsigned width=1;width<=1000000;width+=99999) {
        orchard_boundary edge={0};
        assert(orchard_boundary_read(&edge,2,65535,0,base-5000,base-3000));
        assert(orchard_boundary_read(&edge,2,65535,0,base,base));
        assert(!orchard_boundary_current(&edge,2,65536,6,base-1,base+2000000));
        assert(orchard_boundary_read(&edge,2,65536,0,base+width,base+width));
        assert(orchard_boundary_read(&edge,2,65536,0,base+width+1,base+width+1));
        assert(edge.lower_ns==base && edge.upper_ns==base+width);
        assert(orchard_boundary_current(&edge,2,65536,6,base-1,base+2000000));
        assert(!orchard_boundary_current(&edge,3,65536,6,base-1,base+2000000));
        assert(!orchard_boundary_current(&edge,2,0,6,base-1,base+2000000));
        assert(!orchard_boundary_current(&edge,2,65536,7,base-1,base+2000000));
        assert(!orchard_boundary_current(&edge,2,65536,6,base,base+2000000));
        assert(!orchard_boundary_current(&edge,2,65536,6,base-1,edge.last_ns));
        for (t_u32 ppm=1;ppm<=1000;++ppm) {
            const t_u64 drift=(16384u*ppm+999)/1000;
            const t_u64 low=base+width+4096000+drift,high=base+12288000-drift;
            orchard_home_slot slot={.start_ns=base,.end_ns=base+16384000,.worst_ns=high-low};
            assert(orchard_boundary_clip(&edge,ppm,&slot));
            assert(slot.start_ns==low && slot.end_ns==high);
            ++slot.worst_ns;
            assert(!orchard_boundary_clip(&edge,ppm,&slot));
            slot.worst_ns=1;
            ++slot.start_ns;
            --slot.end_ns;
            assert(orchard_boundary_clip(&edge,ppm,&slot));
            assert(slot.start_ns==low+1 && slot.end_ns==high-1);
            ++cases;
        }
    }
    orchard_boundary b={0};
    assert(!orchard_boundary_read(&b,0,3,1,base,base));
    assert(!orchard_boundary_read(&b,1,limit,1,base,base));
    assert(!orchard_boundary_read(&b,1,3,limit-6,base,base));
    assert(!orchard_boundary_read(&b,1,3,1,base,base-1));
    assert(!orchard_boundary_read(&b,1,3,1,base,base+1000001));
    assert(orchard_boundary_read(&b,1,3,1,base,base+1));
    assert(!orchard_boundary_read(&b,1,4,1,base,base+2));
    assert(!orchard_boundary_read(&b,2,4,1,base+2,base+3));
    assert(!orchard_boundary_read(&b,1,4,2,base+2,base+3));
    assert(!orchard_boundary_read(&b,1,5,1,base+2,base+3));
    assert(!orchard_boundary_read(&b,1,4,1,base+999999,base+1000001));
    assert(orchard_boundary_read(&b,1,4,1,base+999999,base+1000000));
    assert(!orchard_boundary_read(&b,1,3,1,base+1000010,base+1000010));
    assert(!orchard_boundary_read(&b,1,5,1,base+1000010,base+1000010));
    orchard_home_slot slot={.start_ns=1,.end_ns=limit,.worst_ns=1};
    assert(!orchard_boundary_clip(&b,0,&slot) && !orchard_boundary_clip(&b,1001,&slot));
    b.lower_ns=limit-16384000+1;
    b.upper_ns=b.lower_ns+1;
    assert(!orchard_boundary_clip(&b,100,&slot));
    assert(cases==11000);
    printf("Local edge: %u drift bounds, wraps, exact costs and both call uncertainties.\n",cases);
}
