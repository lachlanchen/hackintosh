// SPDX-License-Identifier: GPL-2.0-only
// Included by the native peer and the host gate fixture.
private:
#ifdef ORCHARD_PEER_FOLLOW
    friend class OrchardPeerOwner;
    orchard_follow_source invited{};
    bool nominated=false;
#ifdef ORCHARD_PEER_REPEAT
    __attribute__((noinline)) bool pendingSelection(const OrchardPeerSetup &next) const {
        orchard_follow_plan plan{};
        return ops.repeatPeer && ops.host && next.plan(invited,plan) &&
            ops.repeatPeer(ops.host,binding,&plan);
    }
#ifdef ORCHARD_PEER_CONTROL_REPEAT
    // These setters clear root when they change the normalized plan.
    // Repeating a retained preference must not cancel a nominated worker.
    __attribute__((noinline)) bool repeatedTiming(int command,const OrchardPeerSetup &next) const {
        return (command==116 || command==129 || command==132 || command==136) &&
            (next.fields&OrchardPeerSetup::root) && next.selected.probe &&
            next.mode==setup.mode;
    }
#endif
#endif
    __attribute__((noinline)) bool nominate() {
        orchard_follow_plan plan{};
        return ops.selectPeer && ops.host && setup.plan(invited,plan) &&
            ops.selectPeer(ops.host,binding,&plan);
    }
    bool directFollower() const {
        return queue && queue->inGate() && !closed && nominated && invited.probe &&
            ops.call && !ops.call->reserved();
    }
    // Only 117 has a direct live status reply. An owner with a reserved
    // envelope must still pass through the original ticketed methods.
    __attribute__((noinline)) IOReturn followerEnable(apple80211_awdl_sync_enabled *p,bool write) {
        if (!p) return kIOReturnBadArgument;
        if (editingSetup || !directFollower() || !permitted(OrchardSyncEnable)) return kIOReturnNotReady;
        SetupGuard edit(editingSetup);
        apple80211_awdl_sync_enabled enabled{};
        enabled.version=APPLE80211_VERSION;
        enabled.enabled=1;
        apple80211_awdl_sync_enabled input{};
        if (write) {
            input=*p;
            if (input.version>APPLE80211_VERSION || input.unk1 || input.enabled>1)
                return kIOReturnBadArgument;
            if (!input.enabled) {
                if (!ops.selectPeer || !ops.host || !directFollower() ||
                    __builtin_memcmp(&input,p,sizeof(input))) return kIOReturnNotReady;
                const bool stopped=ops.selectPeer(ops.host,binding,nullptr);
                clearTemplates();
                nominated=false;
                invited={};
                setup.fields&=~OrchardPeerSetup::root;
                return stopped ? kIOReturnSuccess : kIOReturnNotReady;
            }
        }
        orchard_sync_request response{};
        uint64_t serial=0;
        if (!readSync(OrchardSyncEnable,serial,&response) || !serial ||
            response.key!=OrchardSyncEnable || response.count!=sizeof(enabled) ||
            __builtin_memcmp(response.bytes,&enabled,sizeof(enabled))) return kIOReturnNotReady;
        const uint64_t expected=serial;
        if (!directFollower() || !readSync(OrchardSyncEnable,serial,nullptr) ||
            serial!=expected || !directFollower() ||
            (write && __builtin_memcmp(&input,p,sizeof(input)))) return kIOReturnNotReady;
        if (!write) *p=enabled;
        return kIOReturnSuccess;
    }
#endif
    OrchardPeerSetup setup{};
    bool editingSetup=false;
    struct SetupGuard {
        bool &held;
        explicit SetupGuard(bool &flag): held(flag) { held=true; }
        ~SetupGuard() { held=false; }
    };

    template<class T>
    static bool enabling(const T &) { return false; }
    static bool enabling(const apple80211_awdl_sync_enabled &r) { return r.enabled==1; }

    template<class T, class Apply>
    IOReturn setPreference(int command,const T *r,Apply apply,unsigned span=sizeof(T)) {
        if (!r) return kIOReturnBadArgument;
        if (!queue || !queue->inGate() || editingSetup) return kIOReturnNotReady;
        SetupGuard edit(editingSetup);
        if (!namedIdle(command)) return kIOReturnNotReady;
        T copy{};
        if (span>sizeof(T)) return kIOReturnBadArgument;
        __builtin_memcpy(&copy,r,span);
        auto next=setup;
        const bool valid=copy.version<=APPLE80211_VERSION && apply(next,copy);
        const bool wantsEnable=command==117 && valid && enabling(copy);
        uint32_t events=valid ? uint32_t(next.fields) : uint32_t(OrchardPeerSetup::refused);
        if (valid && next.configured()) events|=OrchardPeerSetup::complete;
        if (valid && command==117)
            events|=wantsEnable ? OrchardPeerSetup::requested : OrchardPeerSetup::disabled;
        if (__builtin_memcmp(r,&copy,span) || !namedIdle(command,events) ||
            __builtin_memcmp(r,&copy,span)) return kIOReturnNotReady;
        if (!valid) return kIOReturnBadArgument;
        if (wantsEnable) {
#ifdef ORCHARD_PEER_FOLLOW
            if (invited.probe) {
                if (!nominated) nominated=nominate();
                // Not a successful enable until the worker has measured
                // and committed both schedules. No synchronous wait.
                return kIOReturnNotReady;
            }
#endif
#ifdef ORCHARD_PEER_INTENT
            // Apple may enable before setting any timing preferences.
            // Start the address reads only, never acknowledge sync here.
            (void)namedIdle(117,OrchardPeerSetup::listenOnce);
#endif
            return kIOReturnNotReady;
        }
#ifdef ORCHARD_PEER_FOLLOW
        if (nominated) {
#ifdef ORCHARD_PEER_REPEAT
            // SET 134 can change only the selected source and mode. A
            // negative observation is not an instruction to cancel the
            // worker: it may have acquired the plan during the check.
            if (command==134 && next.selected.probe && next.mode==setup.mode)
                return pendingSelection(next) && !__builtin_memcmp(r,&copy,span)
                    ? kIOReturnSuccess : kIOReturnNotReady;
#ifdef ORCHARD_PEER_CONTROL_REPEAT
            // NotReady after acquisition or expiry is read-only. Only
            // the MLAN owner can advance or retire an acquired plan.
            if (repeatedTiming(command,next))
                return pendingSelection(next) && !__builtin_memcmp(r,&copy,span)
                    ? kIOReturnSuccess : kIOReturnNotReady;
#endif
#endif
            if (ops.selectPeer && ops.host) (void)ops.selectPeer(ops.host,binding,nullptr);
            nominated=false;
            invited={};
        }
#endif
        clearTemplates();
        setup=next;
        return kIOReturnSuccess;
    }
    template<class T>
    IOReturn setPreference(int command,const T *r) {
        return setPreference(command,r,[](auto &next,const auto &copy){ return next.set(copy); });
    }
    template<class T>
    IOReturn getPreference(int command,T *r) {
        if (!r) return kIOReturnBadArgument;
        if (!queue || !queue->inGate() || editingSetup) return kIOReturnNotReady;
        SetupGuard edit(editingSetup);
        if (!namedIdle(command)) return kIOReturnNotReady;
        T reply{};
        reply.version=APPLE80211_VERSION;
        if (!setup.get(reply) || !namedIdle(command,OrchardPeerSetup::readBack)) return kIOReturnNotReady;
        *r=reply;
        return kIOReturnSuccess;
    }
    IOReturn setupState(const apple80211_awdl_sync_state *p) {
        return setPreference(134,p,[this](auto &next,const auto &copy) {
#ifdef ORCHARD_PEER_FOLLOW
            if (invited.probe && next.select(copy,invited)) return true;
#endif
            return next.ownRoot(copy,portAddress(1));
        });
    }
    IOReturn setupSlots(const apple80211_awdl_sync_channel_sequence *p) {
        return setPreference(129,p,[](auto &next,const auto &copy) {
            return next.setSlots(reinterpret_cast<const uint8_t *>(&copy));
        },OrchardActiveSequenceBytes);
    }
    IOReturn setupActivation(const apple80211_awdl_sync_enabled *p) {
        return setPreference(117,p,[](auto &next,const auto &copy) {
            if (copy.enabled>1 || copy.unk1) return false;
            if (copy.enabled) return true;
            next.fields&=~OrchardPeerSetup::root;
            return true;
        });
    }

public:
    IOReturn setAWDL_BSSID(apple80211_awdl_bssid *p) override { return setPreference(125,p); }
    IOReturn setAWDL_ELECTION_ID(apple80211_awdl_election_id *p) override { return setPreference(122,p); }
    IOReturn getAWDL_ELECTION_ID(apple80211_awdl_election_id *p) override { return getPreference(122,p); }
    IOReturn setAWDL_ELECTION_METRIC(apple80211_awdl_election_metric *p) override { return setPreference(126,p); }
    IOReturn getAWDL_ELECTION_METRIC(apple80211_awdl_election_metric *p) override { return getPreference(126,p); }
    IOReturn setAWDL_ELECTION_RSSI_THRESHOLDS(apple80211_awdl_election_rssi_thresholds *p) override {
        return setPreference(135,p);
    }
    IOReturn getAWDL_ELECTION_RSSI_THRESHOLDS(apple80211_awdl_election_rssi_thresholds *p) override {
        return getPreference(135,p);
    }
    IOReturn setAWDL_MIN_RATE(apple80211_awdl_min_rate *p) override { return setPreference(213,p); }
    IOReturn getAWDL_MIN_RATE(apple80211_awdl_min_rate *p) override { return getPreference(213,p); }
    IOReturn setAWDL_AF_TX_MODE(apple80211_awdl_af_tx_mode *p) override { return setPreference(208,p); }
    IOReturn getAWDL_AF_TX_MODE(apple80211_awdl_af_tx_mode *p) override { return getPreference(208,p); }
    IOReturn getAWDL_AF_SECONDARY_PAYLOAD_CAPABILITIES(apple80211_awdl_cap *p) override {
        return getPreference(341,p);
    }
