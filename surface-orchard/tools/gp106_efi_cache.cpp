// SPDX-License-Identifier: MIT
// Standalone x86-64 UEFI application. Inspect only the PCI bus driver's
// *existing* RAM copy; never map a BAR or execute a ROM. Only the explicit
// capture target may access a preallocated file on its own USB volume.
#include <Uefi.h>
#include <Protocol/PciIo.h>
#ifdef ORCHARD_EFI_CAPTURE
#if !defined(ORCHARD_EFI_PACKING) || !defined(ORCHARD_EFI_CHAIN) || defined(ORCHARD_EFI_FINGERPRINT)
#error "Capture needs the complete Surface survey and no fingerprint output"
#endif
#include <Protocol/DevicePath.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Guid/FileInfo.h>
#endif
#include "../gpu/gp106/Vbios.hpp"
#ifdef ORCHARD_EFI_FINGERPRINT
#include <mbedtls/sha256.h>
#endif

#if !__STDC_HOSTED__
// The metadata reader copies and clears aggregate values. A freestanding
// EFI application has no CRT; avoid turning these loops back into calls.
extern "C" void *memset(void *dst,int byte,size_t n) {
    auto *p=static_cast<volatile UINT8 *>(dst);
    for (size_t i=0;i<n;++i) p[i]=UINT8(byte);
    return dst;
}
extern "C" void *memcpy(void *dst,const void *src,size_t n) {
    auto *p=static_cast<volatile UINT8 *>(dst);
    const auto *q=static_cast<const UINT8 *>(src);
    for (size_t i=0;i<n;++i) p[i]=q[i];
    return dst;
}
#ifdef ORCHARD_EFI_FINGERPRINT
// CryptoPkg's freestanding C headers use the EDK II memory routines.
extern "C" VOID *EFIAPI SetMem(VOID *dst,UINTN n,UINT8 value) {
    return memset(dst,value,n);
}
extern "C" VOID *EFIAPI CopyMem(VOID *dst,const VOID *src,UINTN n) {
    auto *p=static_cast<volatile UINT8 *>(dst);
    const auto *q=static_cast<const volatile UINT8 *>(src);
    if (reinterpret_cast<UINTN>(dst)>reinterpret_cast<UINTN>(src))
        while (n) { --n; p[n]=q[n]; }
    else for (UINTN i=0;i<n;++i) p[i]=q[i];
    return dst;
}
#endif
#endif

namespace {
using namespace orchard::vbios;
constexpr UINTN limit=UINTN(1)<<47;
constexpr UINTN page=4096;
using PCI=EFI_PCI_IO_PROTOCOL;
using Boot=EFI_BOOT_SERVICES;
static_assert(sizeof(UINTN)==8 && sizeof(CHAR16)==2 && sizeof(EFI_MEMORY_DESCRIPTOR)==40);
static_assert(__builtin_offsetof(PCI,RomImage)==152);

enum class State { missing, duplicate, empty, invalid, changed, unreadable, unrecognized, surface, layout };
struct Report {
    State state;
    UINT32 bytes=0,version=0,images=0;
    bool preos=false;
#ifdef ORCHARD_EFI_FINGERPRINT
    bool fingerprinted=false;
    UINT8 digest[32]{};
#endif
#ifdef ORCHARD_EFI_CHAIN
    CacheGeometry geometry{};
#endif
#ifdef ORCHARD_EFI_CAPTURE
    UINT8 *retained=nullptr;
#endif
};

bool extent(UINTN start,UINTN size) {
    return start>=page && start<limit && size && size<=limit-start;
}

bool readable(const EFI_MEMORY_DESCRIPTOR *map,UINTN bytes,UINTN stride,UINTN address,UINTN length) {
    if (!map || reinterpret_cast<UINTN>(map)%8 || stride<sizeof(*map) || stride%8 || !bytes || bytes%stride ||
        bytes>1024*1024 || !extent(address,length)) return false;
    bool found=false;
    for (UINTN i=0;i<bytes;i+=stride) {
        const auto &d=*reinterpret_cast<const EFI_MEMORY_DESCRIPTOR *>(
            reinterpret_cast<const UINT8 *>(map)+i);
        if (!d.NumberOfPages || d.PhysicalStart%page ||
            d.NumberOfPages>(MAX_UINT64-d.PhysicalStart)/page) return false;
        const auto end=d.PhysicalStart+d.NumberOfPages*page;
        if (address>=end || address+length<=d.PhysicalStart) continue;
        if (found || d.Type!=EfiBootServicesData || (d.Attribute&(EFI_MEMORY_RP|EFI_MEMORY_RUNTIME)) ||
            address<d.PhysicalStart || address+length>end) return false;
        found=true;
    }
    return found;
}

bool mapped(Boot &boot,UINTN address,UINTN length) {
    UINTN size=0,key=0,stride=0;
    UINT32 version=0;
    if (boot.GetMemoryMap(&size,nullptr,&key,&stride,&version)!=EFI_BUFFER_TOO_SMALL ||
        !size || size>1024*1024-2*page) return false;
    size+=2*page;
    const UINTN capacity=size;
    VOID *buffer=nullptr;
    if (boot.AllocatePool(EfiLoaderData,capacity,&buffer)!=EFI_SUCCESS || !buffer) return false;
    auto *map=static_cast<EFI_MEMORY_DESCRIPTOR *>(buffer);
    const bool ok=boot.GetMemoryMap(&size,map,&key,&stride,&version)==EFI_SUCCESS &&
        size<=capacity && version==EFI_MEMORY_DESCRIPTOR_VERSION &&
        readable(map,size,stride,address,length);
    return boot.FreePool(buffer)==EFI_SUCCESS && ok;
}

bool selected(PCI &device,bool &target) {
    UINTN segment=0,bus=0,slot=0,function=0;
    if (!device.GetLocation ||
        device.GetLocation(&device,&segment,&bus,&slot,&function)!=EFI_SUCCESS) return false;
    target=!segment && bus==2 && !slot && !function;
    return true;
}

Report inspectCache(Boot &boot,PCI &device) {
    const volatile PCI &live=device;
    const auto *source=static_cast<const volatile UINT8 *>(live.RomImage);
    const auto size=live.RomSize;
    if (!size && !source) return {State::empty};
    const UINTN addr=reinterpret_cast<UINTN>(source);
    if (!source || !size || size%512 || size>maxBytes || !extent(addr,size))
        return {State::invalid};
    VOID *snapshot=nullptr;
    if (boot.AllocatePool(EfiLoaderData,size,&snapshot)!=EFI_SUCCESS || !snapshot)
        return {State::unreadable};
    const UINTN saved=reinterpret_cast<UINTN>(snapshot);
    const auto current=[&] {
        bool found=false;
        return selected(device,found) && found && live.RomImage==source && live.RomSize==size;
    };
    Report result{State::unreadable};
    if (extent(saved,size) && (saved>=addr+size || saved+size<=addr) &&
        mapped(boot,addr,size) && current()) {
        auto *data=static_cast<UINT8 *>(snapshot);
        for (UINTN i=0;i<size;++i) data[i]=source[i];
        Layout info{};
        const auto verdict=inspect({data,size},info);
#ifdef ORCHARD_EFI_CHAIN
        Report match{State::surface,UINT32(size)};
        const bool surface=verdict==Result::wrongDevice && surfaceCacheRecord({data,size},&match.geometry);
#else
        const bool surface=verdict==Result::wrongDevice && surfaceCacheRecord({data,size});
#ifdef ORCHARD_EFI_FINGERPRINT
        Report match{State::surface,UINT32(size)};
#endif
#endif
#ifdef ORCHARD_EFI_FINGERPRINT
        if (surface && (size==0x80000 || size==0x90000))
            match.fingerprinted=mbedtls_sha256(data,size,match.digest,0)==0;
#endif
        bool same=current();
        for (UINTN i=0;i<size && same;++i) same=data[i]==source[i];
#ifdef ORCHARD_EFI_CAPTURE
        // Transfer ownership only after the exact Surface survey and
        // byte-for-byte resampling. Never save a generic PCI option ROM.
        if (surface && same) {
            same=current();
            if (same) {
                match.retained=data;
                return match;
            }
        }
#endif
        for (UINTN i=0;i<size;++i) static_cast<volatile UINT8 *>(snapshot)[i]=0;
        if (!same || !current()) result={State::changed};
#if defined(ORCHARD_EFI_FINGERPRINT) || defined(ORCHARD_EFI_CHAIN)
        else if (surface) result=match;
#else
        else if (surface) result={State::surface,UINT32(size)};
#endif
        else if (verdict!=Result::layoutOnly || info.primary.offset || !info.version ||
                 info.version==MAX_UINT32) {
            result={State::unrecognized};
#if defined(ORCHARD_EFI_FINGERPRINT) || defined(ORCHARD_EFI_CHAIN)
            result.bytes=UINT32(size);
#endif
        }
        else result={State::layout,UINT32(size),info.version,info.images,bool(info.preos.code.bytes)};
    }
    if (boot.FreePool(snapshot)!=EFI_SUCCESS) return {State::unreadable};
    return result;
}

Report probe(Boot &boot) {
    EFI_GUID id=EFI_PCI_IO_PROTOCOL_GUID;
    EFI_HANDLE *handles=nullptr;
    UINTN count=0;
    const auto status=boot.LocateHandleBuffer(ByProtocol,&id,nullptr,&count,&handles);
    if (status==EFI_NOT_FOUND) return {State::missing};
    if (status!=EFI_SUCCESS || !handles) return {State::unreadable};
    Report result{State::missing};
    PCI *match=nullptr;
    if (!count || count>4096) result={State::invalid};
    else for (UINTN i=0;i<count;++i) {
        VOID *io=nullptr;
        bool target=false;
        if (!handles[i] || boot.HandleProtocol(handles[i],&id,&io)!=EFI_SUCCESS || !io ||
            !selected(*static_cast<PCI *>(io),target)) {
            result={State::unreadable};
            break;
        }
        if (!target) continue;
        if (match) {
            result={State::duplicate};
            break;
        }
        match=static_cast<PCI *>(io);
    }
    if (boot.FreePool(handles)!=EFI_SUCCESS) return {State::unreadable};
    if (match && result.state==State::missing) return inspectCache(boot,*match);
    return result;
}

struct Line {
    CHAR16 data[152]{};
    UINTN n=0;
    void put(const char *s) {
        while (*s && n+1<sizeof(data)/sizeof(*data)) data[n++]=*s++;
    }
#ifdef ORCHARD_EFI_CHAIN
    void number(UINT32 value) {
        char digits[11]{};
        unsigned i=10;
        do { digits[--i]=char('0'+value%10); value/=10; } while (value);
        put(digits+i);
    }
    void estimate(UINT32 sizes) {
        number(sizes>>16); put("/"); number(sizes&65535u);
    }
#endif
    void hex(UINT32 value) {
        put("0x");
        for (unsigned i=0;i<8 && n+1<sizeof(data)/sizeof(*data);++i) {
            unsigned x=(value>>(28-4*i))&15;
            data[n++]=CHAR16(x<10 ? x+'0' : x+'A'-10);
        }
    }
};

EFI_STATUS display(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL &console,const Report &r) {
    Line line;
    line.put("Orchard PCI 02:00.0 ROM cache: ");
    switch (r.state) {
    case State::missing: line.put("no matching location"); break;
    case State::duplicate: line.put("ambiguous location"); break;
    case State::empty: line.put("not provided"); break;
    case State::invalid: line.put("invalid size or location"); break;
    case State::changed: line.put("unstable"); break;
    case State::unreadable: line.put("not verified in RAM"); break;
    case State::unrecognized:
        line.put("no validated GP106 layout");
#if defined(ORCHARD_EFI_FINGERPRINT) || defined(ORCHARD_EFI_CHAIN)
        line.put(", bytes "); line.hex(r.bytes);
#endif
        break;
    case State::surface:
        line.put("Surface metadata only, NOT validated\r\nbytes "); line.hex(r.bytes);
        line.put(" PCI 1C20 E0 1C00 BIT i 0000 BIOS 86.06.62.00.01");
        break;
    case State::layout:
        line.put("GP106 layout only\r\nbytes "); line.hex(r.bytes);
        line.put(" BIOS "); line.hex(r.version);
        line.put(" images "); line.hex(r.images);
        line.put(r.preos ? " PRE_OS present" : " no PRE_OS");
        break;
    }
    line.put("\r\n");
#ifdef ORCHARD_EFI_CHAIN
    if (r.state==State::surface && r.geometry.banks) {
        if (console.OutputString(&console,line.data)!=EFI_SUCCESS) return EFI_DEVICE_ERROR;
        line=Line{};
        line.put("E0 count "); line.number(r.geometry.banks);
        if (r.geometry.init) {
            line.put(", estimated IMEM/DMEM "); line.estimate(r.geometry.init);
            if (r.geometry.combined) {
                line.put(", combined "); line.estimate(r.geometry.combined);
            }
            line.put(" blocks");
        }
        line.put("\r\n");
#ifdef ORCHARD_EFI_PACKING
        if (console.OutputString(&console,line.data)!=EFI_SUCCESS) return EFI_DEVICE_ERROR;
        line=Line{};
        line.put("DEVINIT comparison: ");
        switch (r.geometry.check) {
        case CacheGeometry::Check::measured:
            line.put(r.geometry.biosData ? "B+i, conflicts " : "i only, conflicts ");
            line.hex(r.geometry.conflicts);
            break;
        case CacheGeometry::Check::biosConflict: line.put("BIOSDATA conflict"); break;
        case CacheGeometry::Check::pointers: line.put("source disagreement"); break;
        case CacheGeometry::Check::unavailable: line.put("no placement"); break;
        }
        line.put("\r\n");
#endif
    }
#endif
#ifdef ORCHARD_EFI_FINGERPRINT
    if (r.state==State::surface && r.fingerprinted) {
        if (console.OutputString(&console,line.data)!=EFI_SUCCESS) return EFI_DEVICE_ERROR;
        line=Line{};
        line.put("Cache SHA256: ");
        constexpr char hex[]="0123456789abcdef";
        for (UINT8 b:r.digest) {
            line.data[line.n++]=hex[b>>4];
            line.data[line.n++]=hex[b&15];
        }
        line.put("\r\n");
    }
#endif
    return console.OutputString(&console,line.data);
}
#ifdef ORCHARD_EFI_CAPTURE
#include "gp106_efi_capture.inc"
#endif
}

extern "C" EFI_STATUS EFIAPI EfiMain(EFI_HANDLE imageHandle,EFI_SYSTEM_TABLE *system) {
    (void)imageHandle;
    if (!system || system->Hdr.Signature!=EFI_SYSTEM_TABLE_SIGNATURE || !system->BootServices ||
        system->BootServices->Hdr.Signature!=EFI_BOOT_SERVICES_SIGNATURE ||
        !system->BootServices->LocateHandleBuffer || !system->BootServices->HandleProtocol ||
        !system->BootServices->AllocatePool || !system->BootServices->FreePool ||
        !system->BootServices->GetMemoryMap || !system->ConOut || !system->ConOut->OutputString)
        return EFI_INVALID_PARAMETER;
    const auto report=probe(*system->BootServices);
#ifdef ORCHARD_EFI_CAPTURE
    const bool saved=capture(*system->BootServices,imageHandle,report);
    if (report.retained) clearPool(*system->BootServices,report.retained,report.bytes);
    if (saved) {
        Line line;
        line.put(report.state==State::surface ? "Orchard USB: ROM copy matched\r\n" :
                                                "Orchard USB: status only\r\n");
        system->ConOut->OutputString(system->ConOut,line.data);
    }
#endif
    if (display(*system->ConOut,report)!=EFI_SUCCESS) return EFI_DEVICE_ERROR;
    return report.state==State::layout ? EFI_SUCCESS : EFI_NOT_FOUND;
}
