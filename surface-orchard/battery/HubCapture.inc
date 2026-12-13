// Included in BigSurface's SurfaceSerialHubDriver.cpp; workloop owns capture state.
#ifndef ORCHARD_BATTERY_HOST_TEST
#include <IOKit/IOUserClient.h>
#include <kern/clock.h>
#endif

static uint64_t orchardUptimeNS() {
    uint64_t t;
    absolutetime_to_nanoseconds(mach_absolute_time(),&t);
    return t;
}

IOReturn SurfaceSerialHubDriver::setProperties(OSObject *obj) {
    auto dict=OSDynamicCast(OSDictionary,obj);
    if (!dict || !dict->getObject("OrchardReadPacks")) return IOService::setProperties(obj);
    if (dict->getCount()!=1 || dict->getObject("OrchardReadPacks")!=kOSBooleanTrue)
        return kIOReturnBadArgument;
    if (IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
        return kIOReturnNotPrivileged;
    if (getProperty("OrchardSB2BatteryTrial")!=kOSBooleanTrue ||
        getProperty("OrchardPackEvents")!=kOSBooleanTrue || !command_gate || isInactive())
        return kIOReturnUnsupported;
    return command_gate->runAction(OSMemberFunctionCast(IOCommandGate::Action,this,&SurfaceSerialHubDriver::orchardStartRead));
}

void SurfaceSerialHubDriver::orchardInvalidate(const char *reason) {
    orchardCapture.cancel();
    orchardPublished=false;
    removeProperty("OrchardPackState");
    removeProperty("OrchardPacks");
    removeProperty("OrchardPackSampleNS");
    if (reason) setProperty("OrchardPackState",reason);
}

IOReturn SurfaceSerialHubDriver::orchardStartRead() {
    const uint64_t ns=orchardUptimeNS();
    if (!awake || isInactive()) return kIOReturnNotReady;
    if (orchardStartNS && ns-orchardStartNS<5000000000ull) return kIOReturnBusy;
    orchardStartNS=ns;
    orchardInvalidate(nullptr);
    if (!setProperty("OrchardPackState","pending")) return kIOReturnNoResources;
    orchardCapture.begin();
    return orchardSendRead();
}

IOReturn SurfaceSerialHubDriver::orchardSendRead() {
    auto q=orchardCapture.query();
    if (awake && !isInactive())
        orchardCapture.pending=sendCommand(orchard_battery::battery,orchard_battery::primary,q.pack,q.cmd,nullptr,0,true);
    if (orchardCapture.pending) return kIOReturnSuccess;
    orchardInvalidate("send-failed");
    return kIOReturnNotReady;
}

bool SurfaceSerialHubDriver::orchardReply(const SurfaceSerialCommand *c,const UInt8 *data,size_t len) {
    // The hub has already validated the payload CRC. Observe existing events;
    // never subscribe, consume them or send a replacement request here.
    if (c->request_id<SSH_REQID_MIN) {
        if ((orchardCapture.active || orchardPublished) &&
            (c->target_category==SSH_TC_BAS ||
             (c->target_category==SSH_TC_BAT && (c->command_id==SSH_EVENT_CID_BAT_BIX ||
              c->command_id==SSH_EVENT_CID_BAT_BST || c->command_id==SSH_EVENT_CID_BAT_PSR))))
            orchardInvalidate("changed");
        return false;
    }
    if (!orchardCapture.active || c->request_id!=orchardCapture.pending) return false;
    if (!awake || isInactive() || orchardUptimeNS()-orchardStartNS>2000000000ull) {
        orchardInvalidate("expired");
        return true;
    }
    using orchard_battery::Result;
    switch (orchardCapture.receive(c->request_id,c->type,c->target_category,c->target_id_out,c->target_id_in,
                                    c->instance_id,c->command_id,data,len)) {
        case Result::ignored: return false;
        case Result::next: orchardSendRead(); break;
        case Result::invalid: orchardInvalidate("invalid-reply"); break;
        case Result::done: {
            OSArray *rows=OSArray::withCapacity(2);
            bool ok=rows!=nullptr;
            for (unsigned i=0; ok && i<2; ++i) {
                const auto &p=orchardCapture.packs[i];
                OSDictionary *row=OSDictionary::withCapacity(9);
                if (!row) { ok=false; break; }
                auto num=[&](const char *key,uint32_t value) {
                    OSNumber *n=OSNumber::withNumber(value,32);
                    if (!n) { ok=false; return; }
                    if (!row->setObject(key,n)) ok=false;
                    n->release();
                };
                num("Instance",i+1);
                ok=ok && row->setObject("Present",p.present ? kOSBooleanTrue : kOSBooleanFalse);
                if (p.present) {
                    num("Unit",p.unit); num("Design",p.design); num("Full",p.full); num("Remaining",p.now);
                    num("DesignMV",p.designMV); num("State",p.flags); num("CycleCount",p.cycles);
                }
                ok=ok && rows->setObject(row);
                row->release();
            }
            ok=ok && setProperty("OrchardPacks",rows) &&
                setProperty("OrchardPackSampleNS",orchardStartNS,64);
            if (rows) rows->release();
            if (!awake || isInactive() || orchardUptimeNS()-orchardStartNS>2000000000ull)
                orchardInvalidate("expired");
            else if (ok && setProperty("OrchardPackState","complete"))
                orchardPublished=true;
            else
                orchardInvalidate("publication-failed");
            break;
        }
    }
    return true;
}
