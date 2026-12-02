#include "../camera/include/OrchardFrontCCI.h"
#include <assert.h>
int main(void)
{
    assert(oc_front_allowed(0,0x300a,2,0));
    assert(!oc_front_allowed(0,0x300a,1,0));
    assert(!oc_front_allowed(0,0x300b,2,0));
    for (unsigned i=0;i<sizeof(global_regs)/sizeof(*global_regs);++i)
        assert(oc_front_allowed(1,global_regs[i].reg,1,global_regs[i].val));
    assert(oc_front_allowed(1,0x0100,1,1) && !oc_front_allowed(1,0x0100,1,2));
    assert(!oc_front_allowed(1,0x300a,2,0) && !oc_front_allowed(1,0,2,0));
    assert(!oc_front_allowed(1,0x3016,1,0xff));
    assert(!oc_front_allowed(1,0x3016,1,0x1f0));
    assert(oc_front_allowed(1,0x3500,3,0xffff0) && !oc_front_allowed(1,0x3500,3,0xffff1));
    assert(!oc_front_allowed(1,0x3814,UINT64_MAX,0));
    assert(!oc_front_allowed(UINT64_MAX,0x300a,2,0));
}
