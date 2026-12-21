// SPDX-License-Identifier: MIT
// Firmware service fault injection. Never opens a file on the host.
namespace {
struct SlotFixture {
    File handle{};
    UINTN offset=0;
    unsigned writes=0;
    bool allocated=false;
    enum Fault { none, readonly, truncated, wrong, small, shortRead, shortWrite, crc,
                 full, flush, changed, badTail, already, count } fault=none;
    UINT8 bytes[slotBytes],temp[slotBytes];
} slot;

EFI_STATUS EFIAPI describeSlot(File *f,EFI_GUID *,UINTN *size,VOID *storage) {
    assert(f==&slot.handle && *size==512);
    auto *info=static_cast<EFI_FILE_INFO *>(storage);
    *size=info->Size=__builtin_offsetof(EFI_FILE_INFO,FileName)+22;
    info->FileSize=slotBytes-(slot.fault==SlotFixture::truncated);
    info->PhysicalSize=slotBytes-(slot.fault==SlotFixture::small);
    info->Attribute=slot.fault==SlotFixture::readonly ? EFI_FILE_READ_ONLY : EFI_FILE_ARCHIVE;
    auto *name=reinterpret_cast<CHAR16 *>(static_cast<UINT8 *>(storage)+__builtin_offsetof(EFI_FILE_INFO,FileName));
    for (UINTN i=0;i<11;++i) name[i]="SB2ROM.DAT"[i];
    if (slot.fault==SlotFixture::wrong) name[1]='Z';
    return EFI_SUCCESS;
}
EFI_STATUS EFIAPI rewindSlot(File *f,UINT64 pos) {
    assert(f==&slot.handle && !pos);
    slot.offset=0;
    return EFI_SUCCESS;
}
EFI_STATUS EFIAPI readSlot(File *f,UINTN *n,VOID *dest) {
    assert(f==&slot.handle && slot.offset<=slotBytes);
    if (*n>slotBytes-slot.offset) *n=slotBytes-slot.offset;
    if (slot.fault==SlotFixture::shortRead && *n) --*n;
    std::memcpy(dest,slot.bytes+slot.offset,*n);
    slot.offset+=*n;
    return EFI_SUCCESS;
}
EFI_STATUS EFIAPI writeSlot(File *f,UINTN *n,VOID *src) {
    assert(f==&slot.handle && !slot.offset && *n==slotBytes && !slot.writes);
    ++slot.writes;
    if (slot.fault==SlotFixture::shortWrite) --*n;
    std::memcpy(slot.bytes,src,*n);
    slot.offset+=*n;
    return EFI_SUCCESS;
}
EFI_STATUS EFIAPI flushSlot(File *f) {
    assert(f==&slot.handle && slot.writes==1);
    if (slot.fault==SlotFixture::changed) slot.bytes[slotBytes-1]^=1;
    return slot.fault==SlotFixture::flush ? EFI_DEVICE_ERROR : EFI_SUCCESS;
}
EFI_STATUS EFIAPI slotPool(EFI_MEMORY_TYPE type,UINTN n,VOID **dest) {
    assert(type==EfiLoaderData && n==slotBytes && !slot.allocated);
    if (slot.fault==SlotFixture::full) return EFI_OUT_OF_RESOURCES;
    slot.allocated=true;
    *dest=slot.temp;
    return EFI_SUCCESS;
}
EFI_STATUS EFIAPI dropSlot(VOID *p) {
    assert(p==slot.temp && slot.allocated);
    for (auto b:slot.temp) assert(!b);
    slot.allocated=false;
    return EFI_SUCCESS;
}
EFI_STATUS EFIAPI slotCrc(VOID *p,UINTN n,UINT32 *out) {
    assert(p==slot.temp && n==slotBytes);
    // The real firmware checksum is checked independently in the OVMF test.
    *out=32;
    return slot.fault==SlotFixture::crc ? EFI_DEVICE_ERROR : EFI_SUCCESS;
}
void checkSlot() {
    UINT8 path[]={3,5,6,0,1,0,0x7f,0xff,4,0};
    auto *usb=reinterpret_cast<EFI_DEVICE_PATH_PROTOCOL *>(path);
    assert(usbPath(usb) && !usbPath(nullptr));
    const unsigned fields[]={0,1,2,3,6,7,8,9};
    for (unsigned i:fields) {
        path[i]^=1;
        assert(!usbPath(usb));
        path[i]^=1;
    }
    Boot boot{};
    boot.CalculateCrc32=slotCrc;
    boot.AllocatePool=slotPool;
    boot.FreePool=dropSlot;
    auto &file=slot.handle;
    file.GetInfo=describeSlot;
    file.SetPosition=rewindSlot;
    file.Read=readSlot;
    file.Write=writeSlot;
    file.Flush=flushSlot;
    Report copyOfSurface{State::surface,sizeof(image)};
    copyOfSurface.retained=image;
    assert(!fillSlot(boot,file,{State::surface,512}));
    for (unsigned i=0;i<SlotFixture::count;++i) {
        slot.fault=SlotFixture::Fault(i);
        slot.writes=0;
        std::memset(slot.bytes,0,slotBytes);
        std::memcpy(slot.bytes,slot.fault==SlotFixture::already ? complete : armed,sizeof(armed));
        if (slot.fault==SlotFixture::badTail) slot.bytes[slotBytes-1]=1;
        const bool saved=fillSlot(boot,file,copyOfSurface);
        assert(!slot.allocated && saved==(slot.fault==SlotFixture::none));
        assert(slot.writes==unsigned(saved || slot.fault==SlotFixture::shortWrite ||
                                     slot.fault==SlotFixture::flush || slot.fault==SlotFixture::changed));
        if (saved) {
            assert(!std::memcmp(slot.bytes,complete,16) && !std::memcmp(slot.bytes+512,image,sizeof(image)));
            assert(!fillSlot(boot,file,copyOfSurface) && !slot.allocated && slot.writes==1);
        }
    }
    std::puts("EFI slot: complete copy, replay, 12 faults and USB path boundaries checked.");
}
}
