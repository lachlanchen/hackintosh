// SPDX-License-Identifier: GPL-2.0-only
#pragma once

namespace orchard::radio {
// The boot worker may observe readiness more than once. Once the first
// operation starts, neither a failure nor a late callback can repeat it.
class IndependentBoot {
public:
    enum Phase : unsigned { idle, claimed, mapped, matched, failed, stopped };
private:
    unsigned phase=idle;
    bool move(Phase from, Phase to) {
        unsigned expected=from;
        return __atomic_compare_exchange_n(&phase,&expected,unsigned(to),false,
                                           __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
public:
    IndependentBoot()=default;
    IndependentBoot(const IndependentBoot &)=delete;
    IndependentBoot &operator=(const IndependentBoot &)=delete;

    Phase state() const { return Phase(__atomic_load_n(&phase,__ATOMIC_ACQUIRE)); }
    void stop() { __atomic_store_n(&phase,unsigned(stopped),__ATOMIC_RELEASE); }

    // The battery service can appear substantially later than IOBSD. Wait
    // only before the claim, never between failed mapping or firmware calls.
    template<class Live, class OnAC, class Pause>
    bool waitForAC(Live live, OnAC onAC, Pause pause) const {
        bool previous=false;
        for (unsigned tick=0;tick<=120;++tick) {
            if (state()!=idle || !live()) return false;
            const bool powered=onAC();
            if (powered && previous) return state()==idle && live();
            previous=powered;
            if (tick<120) pause();
        }
        return false;
    }

    template<class Current, class Map, class Match>
    bool start(Current current, Map map, Match match) {
        if (!move(idle,claimed)) return false;
        if (state()!=claimed || !current() || state()!=claimed || !map() || !move(claimed,mapped)) {
            move(claimed,failed);
            return false;
        }
        if (!current() || state()!=mapped || !match() || !move(mapped,matched)) {
            move(mapped,failed);
            return false;
        }
        return true;
    }
};
}
