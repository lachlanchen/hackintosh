// SPDX-License-Identifier: MIT
// Run only against the pinned GP106 headers, never a device.
#include "../gpu/gp106/FalconBoot.hpp"
#include "../gpu/gp106/FalconRoute.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using u32=uint32_t;
using U32=uint32_t;
#include <hw_psec_gp106.h>
#include <hw_pwr_gp106.h>
#include <hw_mc_gp106.h>

using namespace orchard::pascal::frame::acr;

int main() {
    assert(pmuReset==mc_enable_pwr_enabled_f() && pmuInterrupt==mc_intr_pmu_pending_f());
    auto both=[](auto field,u32 sec2,u32 pmu) {
        assert(u32(field)<4096 && !(u32(field)%4));
        assert(sec2Page+u32(field)==sec2 && pmuPage+u32(field)==pmu);
    };
    both(Status::irq,psec_falcon_irqstat_r(),pwr_falcon_irqstat_r());
    both(Status::mailbox,psec_falcon_mailbox0_r(),pwr_falcon_mailbox0_r());
    both(Status::detail,psec_falcon_mailbox1_r(),pwr_falcon_mailbox1_r());
    both(Status::context,psec_falcon_itfen_r(),pwr_falcon_itfen_r());
    both(Status::control,psec_falcon_cpuctl_r(),pwr_falcon_cpuctl_r());
    both(Status::scrub,psec_falcon_dmactl_r(),pwr_falcon_dmactl_r());
    both(Status::size,psec_falcon_hwcfg_r(),pwr_falcon_hwcfg_r());
    both(Command::clear,psec_falcon_irqsclr_r(),pwr_falcon_irqsclr_r());
    both(Command::clearMask,psec_falcon_irqmclr_r(),pwr_falcon_irqmclr_r());
    both(Command::instructionMode,psec_falcon_imemc_r(0),pwr_falcon_imemc_r(0));
    both(Command::instruction,psec_falcon_imemd_r(0),pwr_falcon_imemd_r(0));
    both(Command::tag,psec_falcon_imemt_r(0),pwr_falcon_imemt_r(0));
    both(Command::dataMode,psec_falcon_dmemc_r(0),pwr_falcon_dmemc_r(0));
    both(Command::data,psec_falcon_dmemd_r(0),pwr_falcon_dmemd_r(0));
    both(Command::vector,psec_falcon_bootvec_r(),pwr_falcon_bootvec_r());
    both(Command::alias,psec_falcon_cpuctl_alias_r(),pwr_falcon_cpuctl_alias_r());
    assert(sec2Page+u32(Command::sec2Instance)==psec_falcon_nxtctx_r());
    assert(sec2Page+u32(Command::request)==psec_falcon_engctl_r());
    assert(sec2Page+u32(Command::interface)==psec_falcon_debug1_r());
    assert(sec2Page+u32(Command::index)==psec_fbif_transcfg_r(1));
    assert(pmuPage+u32(Command::pmuInstance)==pwr_pmu_new_instblk_r());
    u32 index=0;
    for (Command c : {Command::ucode,Command::virt,Command::video,
                      Command::coherent,Command::noncoherent}) {
        assert(pmuPage+u32(c)==pwr_fbif_transcfg_r(index));
        ++index;
    }
    assert(psec_falcon_cpuctl_startcpu_f(1)==2 && pwr_falcon_cpuctl_startcpu_f(1)==2);
    assert(psec_falcon_cpuctl_halt_intr_m()==16 && pwr_falcon_cpuctl_halt_intr_m()==16);
    assert(psec_falcon_cpuctl_cpuctl_alias_en_m()==64);
    std::puts("GP106 PSEC and PPWR: 42 register addresses plus MC and CPU control masks. No I/O.");
}
