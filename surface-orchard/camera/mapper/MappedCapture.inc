// SPDX-License-Identifier: GPL-2.0-only
// Same command, memory and PFN checks as the non-capturing qualification.
// A real receiver gets a new session and retained mapper for every open.
namespace orchard::cio2 {
namespace {
Session *session(oc_dev &d) {
    auto s=static_cast<Session *>(d.mapping);
    if (!s) return nullptr;
    if (s->capture) return d.pci==&s->binding.pci ? s : nullptr;
    return &d==&s->dev && d.pci==s ? s : nullptr;
}

bool ready(Session &s,oc_dev &d) {
    if (!s.capture || s.attempted || d.master || d.quarantine || !s.released ||
        s.capture->dev!=&d || !s.binding.valid()) return false;
    s.attempted=true;
    auto &ring=*s.capture;
    for (const auto &m:modes) {
        if (m.port!=ring.port || m.width!=ring.width || m.height!=ring.height) continue;
        if (!s.storage(m,ring) || !table(ring,m)) return false;
        for (unsigned i=0;i<s.used;++i) {
            Map &e=s.maps[i];
            if (!s.binding.valid() || !e.initialized || !e.bound() ||
                e.dma->synchronize(kIODirectionOut)!=kIOReturnSuccess ||
                !e.segments(true)) return false;
        }
        return s.storage(m,ring) && table(ring,m) && s.binding.valid();
    }
    return false;
}
}

#ifdef ORCHARD_STATION_VIDEO
bool bindCapture(oc_dev &d,oc_cio2 &ring,IOService &owner,const uint64_t &generation,
                 const fusion::StationVideo *station) {
#else
bool bindCapture(oc_dev &d,oc_cio2 &ring,IOService &owner,const uint64_t &generation) {
#endif
    auto pci=static_cast<IOPCIDevice *>(d.pci);
    const uint64_t epoch=__atomic_load_n(&generation,__ATOMIC_ACQUIRE);
    if (!epoch || !pci || d.mapping || d.master || d.quarantine || ring.running ||
        pci->isInactive() || owner.isInactive() || owner.getProvider()!=pci || !pci->isOpen(&owner))
        return false;
    OSObject *parent=pci->copyProperty("iommu-parent");
    auto mapper=OSDynamicCast(IOMapper,parent);
    if (mapper && mapper->metaCast("AppleVTDDeviceMapper") && !mapper->isInactive()) {
        Binding b{*pci,owner,*mapper,generation,epoch,pci->getRegistryEntryID(),
                  mapper->getRegistryEntryID(),systemDomain(),0x402};
#ifdef ORCHARD_STATION_VIDEO
        b.station=station;
#endif
        if (b.valid()) {
            auto s=new Session(b);
            if (s) {
                s->capture=&ring;
                d.mapping=s;
                return true; // transfer the copyProperty retain
            }
        }
    }
    OSSafeReleaseNULL(parent);
    return false;
}

bool activeCapture(oc_dev &d) {
    auto s=session(d);
    return s && s->capture && s->capture->dev==&d && s->attempted &&
        d.master && !d.quarantine && s->binding.valid(true);
}

bool releaseCapture(oc_dev &d) {
    if (!d.mapping) return !d.master && !d.quarantine;
    auto s=session(d);
    if (!s || !s->capture || d.quarantine || d.master || s->capture->running) {
        d.quarantine=true;
        return false;
    }
    const bool valid=s->binding.valid();
    for (unsigned i=0;i<s->used;++i) {
        if (s->maps[i].slot) {
            s->maps[i].release();
            s->released=false;
        }
    }
    const bool ok=valid && s->released && s->binding.valid();
    auto mapper=&s->binding.mapper;
    d.mapping=nullptr;
    delete s;
    mapper->release();
    return ok;
}
}

extern "C" int oc_dma_alloc(oc_dev *d,size_t bytes,oc_dma *slot) {
    auto s=d ? orchard::cio2::session(*d) : nullptr;
    if (!s || d->master || d->quarantine || s->attempted) return -1;
    return s->allocate(slot,bytes);
}
extern "C" int oc_dma_free(oc_dev *d,oc_dma *slot) {
    auto s=d ? orchard::cio2::session(*d) : nullptr;
    if (!s || !slot || d->master || d->quarantine) return -1;
    return s->drop(slot);
}

extern "C" int oc_bus_master(oc_dev *d,bool enabled) {
    auto s=d ? orchard::cio2::session(*d) : nullptr;
    if (!s || !s->capture) return -1;
    auto &b=s->binding;
    if (enabled) {
        if (!orchard::cio2::ready(*s,*d)) return -1;
        d->master=true;
        b.pci.setBusMasterEnable(true);
        return orchard::cio2::activeCapture(*d) ? 0 : -1;
    }
    // A power notification can invalidate the epoch before stop. Still
    // clear bus mastering, but only on our own unchanged PCI endpoint.
    if (!d->master || b.pci.isInactive() || !b.pci.isOpen(&b.owner) ||
        b.owner.getProvider()!=&b.pci || b.pci.getRegistryEntryID()!=b.deviceID ||
        b.pci.configRead32(kIOPCIConfigVendorID)!=0x9d328086 ||
        (b.pci.configRead16(kIOPCIConfigCommand)&~4u)!=b.command) return -1;
    b.pci.setBusMasterEnable(false);
    return b.pci.configRead16(kIOPCIConfigCommand)==b.command ? 0 : -1;
}
