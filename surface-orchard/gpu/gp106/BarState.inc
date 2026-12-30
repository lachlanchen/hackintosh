// SPDX-License-Identifier: MIT
// Body shared by the read-only probe and the isolated copy adapter. Keep
// this in the probe method: an extra call boundary changes its pinned image.
// d holds the provider open; the caller checks the exact PCI command.
constexpr Config no{false,0xffff,-1};
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_POST)
if (d.fence && !d.fence->intact()) return no;
#endif
if (__atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)!=generation || d.owner.isInactive() ||
    d.pci.isInactive() || d.owner.getProvider()!=&d.pci || !d.pci.isOpen(&d.owner) ||
    d.mapper.isInactive() || d.mapper.getPageSize()!=4096 ||
    !d.mapper.metaCast("AppleVTDDeviceMapper")) return no;
OSObject *parent=d.pci.copyProperty("iommu-parent");
auto system=__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE);
const bool ok=d.binding.bound(reinterpret_cast<uintptr_t>(system),
             reinterpret_cast<uintptr_t>(&d.mapper),
             reinterpret_cast<uintptr_t>(OSDynamicCast(IOMapper,parent)));
OSSafeReleaseNULL(parent);
if (!ok) return no;
#if defined(ORCHARD_PMU_FENCED) || defined(ORCHARD_CARD_WINDOW)
auto c=fencedConfig(d.pci,command,permit);
if (!c.card || !permit() || d.pci.configRead32(kIOPCIConfigBaseAddress0)!=base || !permit()) return no;
auto current=d.pci.getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
if (!permit()) return no;
#ifdef ORCHARD_POWER_VISIT
if (current!=d.expectedBar) return no;
#endif
#else
#ifdef ORCHARD_NESTED_POLL
auto c=pollingState();
#else
auto c=pciState(&d.pci);
#endif
if (!c.card || c.power || d.pci.configRead32(kIOPCIConfigBaseAddress0)!=base) return no;
auto current=d.pci.getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
#endif
// The device mapper remains required for DMA. A BAR, however, must
// match the full CPU physical segment, not a translated device IOVA.
IOByteCount length=0;
if (!current || (bar && bar!=current) || current->getLength()!=0x1000000 ||
    current->getPhysicalSegment(0,&length,kIOMemoryMapperNone)!=base ||
    length!=0x1000000) return no;
bar=current; // borrowed from the open provider
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_POST)
if (d.fence && (current!=&d.fence->bar || !d.fence->intact())) return no;
#endif
return __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==generation ? c : no;
