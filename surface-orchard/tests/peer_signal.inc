// SPDX-License-Identifier: GPL-2.0-only
static void checkSignals(orchard_probe &first,orchard_probe &second) {
    const auto saved=clockNs;
    const auto token=first.token;
    const auto original=second.observation;
    for (unsigned i=0;i<16;++i) {
        Context host{first,second,first.reads.owner,t_u32(token)};
        active=&host;
        host.mainCall=&host;
        clockNs=second.result.sampled_ns;
        scheduled=fault=0;
        auto stale=first.result;
        ++stale.association;
        assert(!takePeerSignal(nullptr,token) && !takePeerSignal(&host,0) &&
               !takePeerSignal(&host,token+1));
        acceptedPeer(&host,stale);
        assert(!host.peerSignal && !scheduled);
        if (i==0) {
            assert(takePeerSignal(&host,token)==1 && !takePeerSignal(&host,token));
        }
        if (i<2 || i==15) {
            acceptedPeer(&host,first.result);
            acceptedPeer(&host,first.result);
            assert(scheduled==1);
            if (i==15) host.associated=0;
            assert(takePeerSignal(&host,token)==(i==15 ? 0u : 2u));
        } else {
            if (i==2) host.mainCall=nullptr;
            if (i==3) clockNs=second.result.requested_ns+100000000;
            if (i==4) --clockNs;
            if (i==5) second.observation=ORCHARD_REJECTED;
            if (i>=6 && i<=12) fault=i;
            if (i==13) host.published=0;
            if (i==14) host.closing=true;
            assert(!takePeerSignal(&host,token) && !scheduled);
        }
        assert(!takePeerSignal(&host,token));
        first.box.cancelled=second.box.cancelled=0;
        second.observation=original;
        active=nullptr;
    }
    scheduled=fault=0;
    clockNs=saved;
    std::puts("Peer signals: two notification orders, 14 lost or late observations.");
}
