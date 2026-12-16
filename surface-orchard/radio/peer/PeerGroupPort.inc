// SPDX-License-Identifier: GPL-2.0-only
// busy pins the assignment. Even a competing command which cannot take
// busy revokes the old serial; a failed list read is never a removal.
bool OrchardPeerPort::groupsCurrent() const {
    return groupsQueued && groupsQueued==__atomic_load_n(&groupSerial,__ATOMIC_ACQUIRE);
}

bool OrchardPeerPort::syncGroups(ifnet_t fn,uint64_t serial,bool up) {
    groupsQueued=0;
    if (!serial || !paired(fn) || !peer->ops.groups) return false;
    const auto &ops=peer->ops;
    uint64_t revision=0;
    if (!ops.groups(ops.host,peer->binding,nullptr,revision) || !revision) return false;
    orchard_groups addresses{};
    auto current=[&]() {
        return __atomic_load_n(&groupSerial,__ATOMIC_ACQUIRE)==serial &&
            (up ? online(fn) : (paired(fn) && orchardPeerDown(fn)));
    };
    if (!current() || (up && !orchardGroupList(fn,index,addresses)) || !current() ||
        !ops.groups(ops.host,peer->binding,&addresses,revision) || !current()) return false;
    if (up) groupsQueued=serial; // eligibility still requires a current firmware echo
    return true;
}

SInt32 OrchardPeerPort::groupCommand(IONetworkController *controller,void *arg) {
    const uint64_t serial=orchard_group_next(&groupSerial);
    if (__atomic_exchange_n(&busy,true,__ATOMIC_ACQ_REL)) return EBUSY;
    auto fn=getIfnet();
    const bool sent=fn && arg==fn && fn==assigned && peer && peer->card==controller &&
        online(fn) && syncGroups(fn,serial,true);
    __atomic_store_n(&busy,false,__ATOMIC_RELEASE);
    return sent ? 0 : ENXIO;
}
