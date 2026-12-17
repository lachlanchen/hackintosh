// SPDX-License-Identifier: GPL-2.0-only
bool OrchardPeerInterface::readSync(orchard_sync_key key,uint64_t &serial,orchard_sync_request *response) {
    return permitted(key) && ops.reply(ops.host,binding,key,serial,response) &&
        (response ? permitted(key) : !closed);
}

IOReturn OrchardPeerInterface::commitSync(const orchard_sync_request &request,
                                          const OrchardPeerCall::Receipt &proof) {
    if (!queue || !queue->inGate() || closed || !ops.change || !ops.host) return kIOReturnNotReady;
    syncTemplate.clear();
    uint64_t ticket=proof.ticket();
    const bool valid=request.count && ticket;
    if (valid && permitted(request.key) && proof.current() &&
        ops.change(ops.host,binding,false,ticket,&request) && permitted(request.key) &&
        ticket==proof.ticket() && proof.consume())
        return kIOReturnSuccess;
    if (!closed) ops.change(ops.host,binding,false,ticket,nullptr);
    return valid ? kIOReturnNotReady : kIOReturnBadArgument;
}
