// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <libkern/libkern.h>
#include <IOKit/IOTypes.h>
#include <machine/types.h>
#include <sys/errno.h>
#ifndef __MAC_15_2
#define __MAC_15_2 150200
#endif
#define __IO80211_TARGET 150200
#define IO80211FAMILY_V2
#define AIRPORT_WCL
#define __PRIVATE_SPI__
typedef u_int32_t ifnet_ctl_cmd_t;
#include <Airport/Apple80211.h>
#include <Airport/macOS15/FaultReporter.h>
#include <IOKit/IOTimerEventSource.h>
#include "NativeScan.hpp"

class MarvellW8897Controller;

// One infrastructure interface, one BSD port. Never publish a second network device.
class OrchardInfra final : public IO80211InfraProtocol {
    OSDeclareDefaultStructors(OrchardInfra)
    friend class OrchardPort;
#include "NativeState.inc"
public:
    bool configure(MarvellW8897Controller *);
    IOReturn online() { return call(Request::ready); }
    IOReturn setRadio(bool active) { return call(Request::power,&active); }
    void shutdown();
    void free() override;
    IOReturn setMacAddress(ether_addr &) override;
#include "NativeABI.inc"
};

class OrchardPort final : public IOEthernetInterface {
    OSDeclareDefaultStructors(OrchardPort)
    OrchardInfra *wifi=nullptr;
    bool bound=false;
public:
    bool configure(IONetworkController *,OrchardInfra *);
    IOService *getProvider() const override;
    IOReturn attachToDataLinkLayer(IOOptionBits,void *) override;
    void detachFromDataLinkLayer(IOOptionBits,void *) override;
    void free() override;
};
