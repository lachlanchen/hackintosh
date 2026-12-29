// SPDX-License-Identifier: GPL-2.0-only
// Only the host fixture replaces an adapter in place. The real driver
// never clears any of these marks during its lifetime.
static void reset_home_fixture(void)
{
    __builtin_memset(&adapter.orchard_first,0,sizeof(adapter.orchard_first));
}

enum home_fault {
    home_ok,home_skip_publish,home_skip_down,home_skip_return,home_other_channel,
    home_roam,home_missed_join,home_early_down,home_peer_down,home_peer_join,
    home_lost_session,home_changed_port,home_old_token,home_next_token,
    home_gap,home_overflow,home_sleep,home_cancel,home_no_station,home_count
};

static void outside_and_back(orchard_probe *slot,enum home_fault fault)
{
    reset_home_fixture();
    const unsigned original=station.curr_bss_params.bss_descriptor.channel;
    assert(orchard_home_primary(original));
    const t_u64 outside=orchard_association(&adapter);
    const t_ptr old=fault==home_overflow ? 0xffffffffU-1 : 69;
    station.curr_bss_params.bss_descriptor.channel=48;
    if (fault!=home_missed_join) orchard_home_joined(&station);
    if (fault!=home_skip_publish && fault!=home_missed_join) {
        assert(!orchard_host_probe_arm(slot,&adapter,old));
        assert(!orchard_host_probe_arm(slot,&adapter,old));
        assert(adapter.orchard_first.publication==old && adapter.orchard_first.outside==outside);
        assert(!slot->armed && !slot->reads.issued && !adapter.orchard_probe_slot);
        orchard_host_probe_abort(slot);
        assert(!slot->box.cancelled);
    }
    assert(!writes && !mapped && !locked && !timer);
    if (fault==home_early_down) orchard_home_down(&station);
    orchard_association_changed(&station);
    if (fault==home_no_station) station.media_connected=MFALSE;
    if (fault!=home_skip_down && fault!=home_early_down)
        orchard_home_down(fault==home_peer_down ? adapter.priv[1] : &station);
    station.media_connected=station.port_open=MFALSE;
    if (fault==home_roam) orchard_association_changed(&station);
    orchard_association_changed(&station);
    station.media_connected=station.port_open=MTRUE;
    station.curr_bss_params.bss_descriptor.channel=fault==home_other_channel ? 48 : original;
    if (fault!=home_skip_return)
        orchard_home_joined(fault==home_peer_join ? adapter.priv[1] : &station);
    station.curr_bss_params.bss_descriptor.channel=original;
    if (fault==home_lost_session) orchard_association_changed(&station);
    if (fault==home_changed_port) {
        orchard_retire(adapter.priv[1]);
        assert(orchard_publish(adapter.priv[1]));
    }
    if (fault==home_sleep) orchard_mailbox_cancel(&slot->box);
    if (fault==home_cancel) orchard_secondary_cancel(&startup);
    if (fault==home_ok) {
        assert(adapter.orchard_first.ready==outside+2 && adapter.orchard_first.down==outside+1);
        assert(orchard_home_resumed(&adapter,startup.association,outside+2,71));
    }
}

static void first_home_refusals(void)
{
    static orchard_probe slot;
    for (unsigned fault=1;fault<home_count;++fault) {
        startup_for_join(fault&1);
        __builtin_memset(&slot,0,sizeof(slot));
        assert(orchard_host_probe_bind(&slot));
        outside_and_back(&slot,(enum home_fault)fault);
        const t_ptr token=fault==home_old_token ? 69 : fault==home_next_token ? 70 :
                          fault==home_gap ? 72 : fault==home_overflow ? (t_ptr)0x100000000ULL : 71;
        assert(!orchard_host_probe_arm(&slot,&adapter,token));
        assert(!slot.reads.issued && !adapter.orchard_probe_slot);
        assert(!writes && !mapped && !timer && !locked && orchard_clock_idle(&adapter));
        adapter.orchard_secondary_owner=MNULL;
    }
    reset_home_fixture();
    printf("First compatible primary: %u unproven transitions refused before a command.\n",home_count-1);
}

#ifdef ORCHARD_PEER_LATE
#ifdef ORCHARD_PEER_JOIN
static void desktop_receipt(void)
{
    static orchard_probe p;
    const unsigned saved=station.curr_bss_params.bss_descriptor.channel;
    enum { clean, noEvent, wrongChannel, wrongToken, channelUpdate, unrecordedJoin,
           unsupported, missingEpoch, duplicateResponse, expired, asleep, occupied, changed, cases };
    unsigned passed=0, refused=0;
    for (unsigned pre=0;pre<6;++pre) for (unsigned fault=0;fault<cases;++fault) {
        reset_home_fixture();
        startup_before_join((pre+fault)&1);
        __builtin_memset(&p,0,sizeof(p));
        assert(orchard_host_probe_bind(&p));
        // A radio reset or RF-channel indication before the station is
        // connected invalidates stale commands but is not a successful join.
        for (unsigned i=0;i<pre;++i) {
            orchard_association_changed(&station);
            orchard_home_down(&station);
            assert(!adapter.orchard_first.receipt_join);
        }
        startup_confirm_join();
        const t_ptr token=31+pre;
        station.curr_bss_params.bss_descriptor.channel=fault==unsupported ? 48 : 44;
        if (fault!=unrecordedJoin) orchard_home_joined(&station);
        if (fault==duplicateResponse) orchard_home_joined(&station);
        if (fault!=noEvent)
            orchard_host_connect_event(&adapter,fault==wrongChannel ? 36 : 44,
                                       fault==wrongToken ? token+1 : token);
        if (fault==channelUpdate) orchard_association_changed(&station);
        if (fault==missingEpoch) {
            orchard_retire(adapter.priv[1]);
            assert(orchard_publish(adapter.priv[1]));
        }
        if (fault==asleep) orchard_mailbox_cancel(&p.box);
        if (fault==occupied) p.family_ns=1;
        orchard_desktop_join j={0};
        const int note=orchard_desktop_note(&j,&p,&adapter,token,now,MNULL);
        assert(note==(fault==clean || fault==expired || fault==changed));
        if (!note) {
            const unsigned why=orchard_host_join_refusal(&p,&adapter,token);
            assert(why>=11 && why<=19);
            assert(!j.published && !j.token);
        }
        if (fault==changed) orchard_association_changed(&station);
        const int ok=orchard_desktop_arm(&j,&p,&adapter,token,now,now+(fault==expired ? 5000000000ULL : 1));
        assert(ok==(fault==clean));
        if (ok) {
            assert(orchard_worker_origin(&p,&adapter) && p.link==startup.association+pre+1);
            assert(!orchard_desktop_arm(&j,&p,&adapter,token,now,now+1));
            orchard_host_probe_abort(&p);
            ++passed;
        } else {
            assert(!p.armed && !adapter.orchard_probe_slot);
            ++refused;
        }
        assert(!p.reads.issued && !writes && !timer && !mapped && !locked);
        station.curr_bss_params.bss_descriptor.channel=saved;
        adapter.orchard_probe_slot=MNULL;
        adapter.orchard_secondary_owner=MNULL;
    }
    reset_home_fixture();
    printf("Joined station: %u exact event pairs, %u invalid sequences refused before GET.\n",passed,refused);
}
#endif

static void desktop_reconnect(void)
{
    static orchard_probe p;
    enum { clean, missedDown, missedJoin, staleGrant, expiredGrant, backdatedGrant,
           changedToken, changedPort, moreLinks, cancel, staleStation, reserved, cases };
    unsigned accepted=0, rejected=0;
    for (unsigned outside=0;outside<2;++outside) for (unsigned fault=0;fault<cases;++fault) {
        reset_home_fixture();
        startup_for_join(fault&1);
        const unsigned home=station.curr_bss_params.bss_descriptor.channel;
        assert(orchard_home_primary(home));
        __builtin_memset(&p,0,sizeof(p));
        assert(orchard_host_probe_bind(&p));
        orchard_desktop_join j={0};
        if (outside) station.curr_bss_params.bss_descriptor.channel=48;
        orchard_home_joined(&station);
#ifdef ORCHARD_PEER_JOIN
        orchard_host_connect_event(&adapter,station.curr_bss_params.bss_descriptor.channel,69);
#endif
        assert(orchard_desktop_note(&j,&p,&adapter,69,now,MNULL)==!outside);
        assert(!adapter.orchard_probe_slot && !p.armed && !p.family_ns);
        orchard_host_probe_abort(&p);
        assert(!p.box.cancelled);
        orchard_association_changed(&station);
        if (fault!=missedDown) orchard_home_down(&station);
        station.media_connected=station.port_open=MFALSE;
        now+=7000000000ULL;
        orchard_association_changed(&station);
        station.media_connected=station.port_open=MTRUE;
        station.curr_bss_params.bss_descriptor.channel=home;
        if (fault!=missedJoin) orchard_home_joined(&station);
#ifdef ORCHARD_PEER_JOIN
        orchard_host_connect_event(&adapter,home,71);
#endif
        const t_ptr token=fault==changedToken ? 72 : 71;
        const int ok=orchard_desktop_note(&j,&p,&adapter,token,now,MNULL);
        assert(ok==(fault!=missedDown && fault!=missedJoin && fault!=changedToken));
        if (fault==changedPort) {
            orchard_retire(adapter.priv[1]);
            assert(orchard_publish(adapter.priv[1]));
        }
        if (fault==moreLinks) orchard_association_changed(&station);
        if (fault==cancel) orchard_mailbox_cancel(&p.box);
        if (fault==staleStation) orchard_secondary_cancel(&startup);
        if (fault==reserved) p.family_ns=~(t_u64)0;
        const t_u64 grant=now-(fault==staleGrant);
        now+=fault==expiredGrant ? 5000000000ULL : 100000;
        const t_u64 check=fault==backdatedGrant ? grant-1 : now;
        const int armed=orchard_desktop_arm(&j,&p,&adapter,token,grant,check);
        assert(armed==(fault==clean));
        if (armed) {
            assert(p.held_token==71 && !p.requested_ns && p.family_ns==~(t_u64)0);
            assert(!orchard_desktop_arm(&j,&p,&adapter,token,grant,check));
            orchard_host_probe_abort(&p);
            assert(p.box.cancelled && !orchard_desktop_arm(&j,&p,&adapter,token,grant,check));
            ++accepted;
        } else {
            assert(!adapter.orchard_probe_slot && !p.armed);
            ++rejected;
        }
        assert(!p.reads.issued && !writes && !timer && !mapped && !locked);
        adapter.orchard_probe_slot=MNULL;
        adapter.orchard_secondary_owner=MNULL;
    }
    reset_home_fixture();
    printf("Desktop handoff: %u deferred reconnects, %u conflicts, no premature GET.\n",accepted,rejected);
}
#endif
