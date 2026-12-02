// Included in BigSurface's SurfaceSerialHubDriver.cpp; workloop owns capture state.
#include <IOKit/IOUserClient.h>
#include <kern/clock.h>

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
    if (getProperty("OrchardSB2BatteryTrial")!=kOSBooleanTrue || !command_gate || isInactive())
        return kIOReturnUnsupported;
    return command_gate->runAction(OSMemberFunctionCast(IOCommandGate::Action,this,&SurfaceSerialHubDriver::orchardStartRead));
}

IOReturn SurfaceSerialHubDriver::orchardStartRead() {
    const uint64_t ns=orchardUptimeNS();
    if (!awake || isInactive()) return kIOReturnNotReady;
    if (orchardStartNS && ns-orchardStartNS<5000000000ull) return kIOReturnBusy;
    orchardStartNS=ns;
    orchardCapture.begin();
    removeProperty("OrchardPacks");
    setProperty("OrchardPackState","pending");
    return orchardSendRead();
}

IOReturn SurfaceSerialHubDriver::orchardSendRead() {
    auto q=orchardCapture.query();
    if (awake && !isInactive())
        orchardCapture.pending=sendCommand(orchard_battery::battery,orchard_battery::primary,q.pack,q.cmd,nullptr,0,true);
    if (orchardCapture.pending) return kIOReturnSuccess;
    orchardCapture.cancel();
    setProperty("OrchardPackState","send-failed");
    return kIOReturnNotReady;
}

bool SurfaceSerialHubDriver::orchardReply(const SurfaceSerialCommand *c,const UInt8 *data,size_t len) {
    if (!orchardCapture.active || c->request_id!=orchardCapture.pending) return false;
    if (!awake || isInactive() || orchardUptimeNS()-orchardStartNS>2000000000ull) {
        orchardCapture.cancel();
        setProperty("OrchardPackState","expired");
        return true;
    }
    using orchard_battery::Result;
    switch (orchardCapture.receive(c->request_id,c->type,c->target_category,c->target_id_out,c->target_id_in,
                                    c->instance_id,c->command_id,data,len)) {
        case Result::ignored: return false;
        case Result::next: orchardSendRead(); break;
        case Result::invalid: setProperty("OrchardPackState","invalid-reply"); break;
        case Result::done: {
            auto rows=OSArray::withCapacity(2);
            bool ok=rows!=nullptr;
            for (unsigned i=0; ok && i<2; ++i) {
                const auto &p=orchardCapture.packs[i];
                auto row=OSDictionary::withCapacity(11);
                if (!row) { ok=false; break; }
                auto num=[&](const char *key,uint32_t value) {
                    auto n=OSNumber::withNumber(value,32);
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
            setProperty("OrchardPackState",ok ? "complete" : "publication-failed");
            break;
        }
    }
    return true;
}
