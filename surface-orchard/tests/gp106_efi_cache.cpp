// SPDX-License-Identifier: MIT
// Test the actual entry point against a tiny set of firmware services.
// No PCI access, ROM loading, file or variable service is populated.
#include <cassert>
#include <cstdio>
#include <cstring>
#ifdef ORCHARD_EFI_FINGERPRINT
#include <CommonCrypto/CommonDigest.h>
#endif
// The EDK II headers supply their own definition for the EFI build.
#undef NULL
#include "../tools/gp106_efi_cache.cpp"

namespace {
enum class Fault { ok, absent, duplicate, empty, moved, changed, badLayout, stale, protectedMap,
                   overlapping, spanning, badStride, noSpace, locationFailed, end };
alignas(4096) UINT8 image[0x90000],copy[sizeof(image)];
UINTN span=16384;
alignas(8) UINT8 descriptors[16384];
PCI pci[2];
EFI_HANDLE handles[2];
unsigned locations,freed;
Fault fault;
char output[352];

EFI_STATUS EFIAPI locate(EFI_LOCATE_SEARCH_TYPE type,EFI_GUID *id,VOID *key,UINTN *n,EFI_HANDLE **out) {
    const EFI_GUID expected=EFI_PCI_IO_PROTOCOL_GUID;
    assert(type==ByProtocol && !key && !std::memcmp(id,&expected,sizeof(expected)));
    *n=2;
    *out=handles;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI protocol(EFI_HANDLE h,EFI_GUID *,VOID **out) {
    assert(h==&pci[0] || h==&pci[1]);
    *out=h;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI location(PCI *p,UINTN *segment,UINTN *bus,UINTN *slot,UINTN *fn) {
    *segment=*slot=*fn=0;
    if (p==pci) {
        *bus=fault==Fault::duplicate ? 2 : 1;
        return EFI_SUCCESS;
    }
    *bus=fault==Fault::absent ? 3 : 2;
    ++locations;
    if (locations==3 && fault==Fault::moved) *slot=1;
    if (locations==3 && fault==Fault::changed) image[span-1]^=1;
    if (locations==4 && fault==Fault::stale) p->RomSize-=512;
    return fault==Fault::locationFailed ? EFI_DEVICE_ERROR : EFI_SUCCESS;
}

EFI_STATUS EFIAPI allocate(EFI_MEMORY_TYPE type,UINTN n,VOID **p) {
    assert(type==EfiLoaderData);
    if (fault==Fault::noSpace) return EFI_OUT_OF_RESOURCES;
    assert(n==span || n==2*page+96);
    *p=n==span ? copy : descriptors;
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI release(VOID *p) {
    const unsigned mask=p==handles ? 1 : p==descriptors ? 2 : p==copy ? 4 : 0;
    assert(mask && !(freed&mask));
    freed|=mask;
    if (p==copy) for (auto byte:copy) assert(!byte);
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI describe(UINTN *size,EFI_MEMORY_DESCRIPTOR *map,UINTN *key,UINTN *stride,UINT32 *version) {
    const auto old=*size;
    *size=96;
    *key=1;
    *version=EFI_MEMORY_DESCRIPTOR_VERSION;
    *stride=fault==Fault::badStride ? 47 : 48;
    if (!map) return EFI_BUFFER_TOO_SMALL;
    assert(old>=96 && map==reinterpret_cast<EFI_MEMORY_DESCRIPTOR *>(descriptors));
    std::memset(descriptors,0,96);
    map->Type=EfiBootServicesData;
    map->PhysicalStart=reinterpret_cast<UINTN>(image);
    map->NumberOfPages=fault==Fault::spanning ? 3 : sizeof(image)/page;
    if (fault==Fault::protectedMap) map->Attribute=EFI_MEMORY_RP;
    auto *other=reinterpret_cast<EFI_MEMORY_DESCRIPTOR *>(descriptors+48);
    *other=*map;
    if (fault!=Fault::overlapping) other->PhysicalStart+=sizeof(image);
    return EFI_SUCCESS;
}

EFI_STATUS EFIAPI print(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *,CHAR16 *s) {
    size_t i=std::strlen(output);
    for (;*s;++s) {
        assert(i+1<sizeof(output) && *s<128);
        output[i++]=char(*s);
    }
    output[i]=0;
    return EFI_SUCCESS;
}
}

#ifdef ORCHARD_EFI_CAPTURE
#include "gp106_efi_capture.inc"
#endif

void testCache(const uint8_t *input,size_t size,const uint8_t *observed,size_t bytes) {
    assert(size<span && bytes<span);
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL console{};
    console.OutputString=print;
    Boot svc{};
    svc.Hdr.Signature=EFI_BOOT_SERVICES_SIGNATURE;
    svc.LocateHandleBuffer=locate;
    svc.HandleProtocol=protocol;
    svc.GetMemoryMap=describe;
    svc.AllocatePool=allocate;
    svc.FreePool=release;
    EFI_SYSTEM_TABLE table{};
    table.Hdr.Signature=EFI_SYSTEM_TABLE_SIGNATURE;
    table.ConOut=&console;
    table.BootServices=&svc;
    assert(EfiMain(nullptr,nullptr)==EFI_INVALID_PARAMETER);
    for (unsigned i=0;i<unsigned(Fault::end);++i) {
        fault=Fault(i);
        output[0]=0;
        freed=locations=0;
        for (unsigned j=0;j<2;++j) {
            handles[j]=&pci[j];
            pci[j].GetLocation=location;
        }
        std::memset(image,0xff,sizeof(image));
        std::memcpy(image,input,size);
        if (fault==Fault::badLayout) image[0]^=1;
        pci[1].RomSize=fault==Fault::empty ? 0 : span;
        pci[1].RomImage=fault==Fault::empty ? nullptr : image;
        const auto result=EfiMain(nullptr,&table);
        const bool valid=fault==Fault::ok;
        assert(result==(valid ? EFI_SUCCESS : EFI_NOT_FOUND));
        assert(std::strstr(output,"Orchard PCI 02:00.0 ROM cache: ")==output);
        assert(bool(std::strstr(output," BIOS 0x"))==valid);
        assert(bool(std::strstr(output,"PRE_OS present"))==valid);
        assert(!std::strstr(output,"SHA256"));
        assert(freed==((fault>=Fault::absent && fault<=Fault::empty) ||
                       fault==Fault::noSpace || fault==Fault::locationFailed ? 1u : 7u));
    }
    const Fault changes[]={Fault::ok,Fault::moved,Fault::changed,Fault::stale};
    const UINTN lengths[]={16384,0x7fe00,0x80000,0x80200,0x8fe00,0x90000};
    for (auto length:lengths) for (auto change:changes) {
        span=length;
        output[0]=0;
        fault=change;
        freed=locations=0;
        std::memset(image,0xff,sizeof(image));
        std::memcpy(image,observed,bytes);
        pci[1].RomImage=image;
        pci[1].RomSize=span;
        assert(EfiMain(nullptr,&table)==EFI_NOT_FOUND && freed==7);
        assert(bool(std::strstr(output,"Surface metadata only, NOT validated"))==(change==Fault::ok));
        assert(bool(std::strstr(output,"PCI 1C20 E0 1C00 BIT i 0000 BIOS 86.06.62.00.01"))==(change==Fault::ok));
        assert(!std::strstr(output,"GP106 layout only"));
        const char *hash=std::strstr(output,"Cache SHA256: ");
#ifdef ORCHARD_EFI_CHAIN
        const bool geometry=change==Fault::ok && (span==0x80000 || span==0x90000);
        assert(bool(std::strstr(output,"E0 count 1"))==geometry);
        assert(!geometry || std::strstr(output,"estimated IMEM/DMEM 2/9, combined 20/9 blocks\r\n"));
#ifdef ORCHARD_EFI_PACKING
        const char *transfer=std::strstr(output,"DEVINIT comparison: ");
        assert(bool(transfer)==geometry);
        assert(!transfer || !std::strcmp(transfer,"DEVINIT comparison: source disagreement\r\n"));
#endif
#else
        assert(!std::strstr(output,"E0 count"));
#endif
#ifdef ORCHARD_EFI_FINGERPRINT
        if (change==Fault::ok && (span==0x80000 || span==0x90000)) {
            unsigned char expected[CC_SHA256_DIGEST_LENGTH]{};
            assert(hash && CC_SHA256(image,CC_LONG(span),expected));
            char digits[65]{};
            for (unsigned i=0;i<sizeof(expected);++i)
                std::snprintf(digits+2*i,3,"%02x",unsigned(expected[i]));
            const auto *value=hash+std::strlen("Cache SHA256: ");
            assert(!std::strncmp(value,digits,64) && !std::strcmp(value+64,"\r\n"));
        } else
#endif
            assert(!hash);
    }
    span=16384;
    std::puts("Surface cache: six sizes x four stability checks, all refused as layouts.");
#ifdef ORCHARD_EFI_FINGERPRINT
    std::puts("Two complete cache fingerprints match CommonCrypto; no output for 22 other cases.");
#endif
    EFI_MEMORY_DESCRIPTOR d{};
    d.Type=EfiBootServicesData;
    d.PhysicalStart=page;
    d.NumberOfPages=3;
    auto can=[&](UINTN addr,UINTN len) { return readable(&d,sizeof(d),sizeof(d),addr,len); };
    assert(!can(0,page) && !can(page,0) && !can(limit-1,2) && !can(page,3*page+1));
    assert(can(page,3*page) && can(4*page-1,1));
    d.NumberOfPages=MAX_UINT64;
    assert(!can(page,1));
    d.NumberOfPages=1;
    d.Type=EfiMemoryMappedIO;
    assert(!can(page,1));
    d.Type=EfiBootServicesData;
    d.Attribute=EFI_MEMORY_RUNTIME;
    assert(!can(page,1));
#ifdef ORCHARD_EFI_CAPTURE
    checkSlot();
#endif
    std::printf("UEFI cache: one synthetic GP106 layout, %u refusals, no device or file I/O.\n",
                unsigned(Fault::end)-1);
}
