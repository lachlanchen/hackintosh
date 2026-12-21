// SPDX-License-Identifier: MIT
// The slot is explicitly provisioned on the removable boot volume. No
// device enumeration, create, resize, delete, SetInfo or variable access.
using File=EFI_FILE_PROTOCOL;
constexpr UINTN headerBytes=512, slotBytes=headerBytes+0x90000;
constexpr char armed[16]="SB2ROM-SLOT-V1";
constexpr char complete[16]="SB2ROM-READ-V1";
static_assert(UINT32(State::missing)==0 && UINT32(State::surface)==7 && UINT32(State::layout)==8);

void clearPool(Boot &boot,UINT8 *data,UINTN count) {
    for (UINTN i=0;i<count;++i) static_cast<volatile UINT8 *>(data)[i]=0;
    boot.FreePool(data);
}

bool usbPath(const EFI_DEVICE_PATH_PROTOCOL *first) {
    if (!first) return false;
    auto *p=reinterpret_cast<const UINT8 *>(first);
    bool usb=false,disk=false;
    for (UINTN used=0;used<=1024-4;) {
        const unsigned size=unsigned(p[2])+(unsigned(p[3])<<8);
        if (size<4 || size>1024-used) return false;
        if (p[0]==END_DEVICE_PATH_TYPE)
            return usb && size==4 && p[1]==END_ENTIRE_DEVICE_PATH_SUBTYPE;
        if (disk) return false;
        if (p[0]==MESSAGING_DEVICE_PATH) {
            if (p[1]!=MSG_USB_DP || size!=sizeof(USB_DEVICE_PATH)) return false;
            usb=true;
        } else if (p[0]==MEDIA_DEVICE_PATH) {
            if (!usb || p[1]!=MEDIA_HARDDRIVE_DP || size!=sizeof(HARDDRIVE_DEVICE_PATH)) return false;
            disk=true;
        } else if (usb || (p[0]!=HARDWARE_DEVICE_PATH && p[0]!=ACPI_DEVICE_PATH)) return false;
        p+=size;
        used+=size;
    }
    return false;
}

template<class T> T *protocol(Boot &boot,EFI_HANDLE handle,EFI_GUID id) {
    VOID *out=nullptr;
    return handle && boot.HandleProtocol(handle,&id,&out)==EFI_SUCCESS ? static_cast<T *>(out) : nullptr;
}

bool sameSlot(File &file,const UINT8 *expected) {
    if (file.SetPosition(&file,0)!=EFI_SUCCESS) return false;
    UINT8 buf[1024];
    for (UINTN off=0;off<slotBytes;) {
        const UINTN n=slotBytes-off<sizeof(buf) ? slotBytes-off : sizeof(buf);
        UINTN got=n;
        if (file.Read(&file,&got,buf)!=EFI_SUCCESS || got!=n) return false;
        for (UINTN j=0;j<n;++j)
            if (buf[j]!=(expected ? expected[off+j] :
                    off+j<sizeof(armed) ? UINT8(armed[off+j]) : 0)) return false;
        off+=n;
    }
    UINTN trailing=1;
    return file.Read(&file,&trailing,buf)==EFI_SUCCESS && !trailing;
}

bool slotInfo(File &file) {
    EFI_GUID type=EFI_FILE_INFO_ID;
    alignas(EFI_FILE_INFO) UINT8 storage[512]{};
    auto *info=reinterpret_cast<EFI_FILE_INFO *>(storage);
    UINTN size=sizeof(storage);
    constexpr char name[]="SB2ROM.DAT";
    if (!file.GetInfo || file.GetInfo(&file,&type,&size,info)!=EFI_SUCCESS ||
        size>sizeof(storage) || size<__builtin_offsetof(EFI_FILE_INFO,FileName)+sizeof(name)*2 ||
        info->Size!=size || info->FileSize!=slotBytes || info->PhysicalSize<slotBytes ||
        (info->Attribute&~EFI_FILE_ARCHIVE)) return false;
    auto *s=reinterpret_cast<const CHAR16 *>(storage+__builtin_offsetof(EFI_FILE_INFO,FileName));
    for (UINTN i=0;i<sizeof(name);++i) if (s[i]!=UINT8(name[i])) return false;
    return true;
}

bool fillSlot(Boot &boot,File &file,const Report &r) {
    if (!file.SetPosition || !file.Read || !file.Write || !file.Flush || !boot.CalculateCrc32 ||
        (r.state==State::surface)!=bool(r.retained) ||
        (r.retained && (!r.bytes || r.bytes%512 || r.bytes>slotBytes-headerBytes)) ||
        !slotInfo(file) || !sameSlot(file,nullptr)) return false;
    VOID *pool=nullptr;
    if (boot.AllocatePool(EfiLoaderData,slotBytes,&pool)!=EFI_SUCCESS || !pool) return false;
    auto *data=static_cast<UINT8 *>(pool);
    for (UINTN i=0;i<slotBytes;++i) data[i]=0;
    for (UINTN i=0;i<sizeof(complete);++i) data[i]=UINT8(complete[i]);
    auto put=[&](unsigned off,UINT32 value) {
        for (unsigned j=0;j<4;++j) data[off+j]=UINT8(value>>(8*j));
    };
    put(16,UINT32(r.state));
    if (r.retained) {
        put(20,r.bytes);
        for (UINTN i=0;i<r.bytes;++i) data[headerBytes+i]=r.retained[i];
    }
    // Checksum is for torn writes only, not firmware provenance.
    UINT32 crc=0;
    bool ok=boot.CalculateCrc32(data,slotBytes,&crc)==EFI_SUCCESS;
    put(24,crc);
    UINTN length=slotBytes;
    ok=ok && file.SetPosition(&file,0)==EFI_SUCCESS &&
        file.Write(&file,&length,data)==EFI_SUCCESS && length==slotBytes &&
        file.Flush(&file)==EFI_SUCCESS && slotInfo(file) && sameSlot(file,data);
    clearPool(boot,data,slotBytes);
    return ok;
}

bool capture(Boot &boot,EFI_HANDLE image,const Report &r) {
    auto *loaded=protocol<EFI_LOADED_IMAGE_PROTOCOL>(boot,image,EFI_LOADED_IMAGE_PROTOCOL_GUID);
    if (!loaded || !loaded->DeviceHandle ||
        !usbPath(protocol<EFI_DEVICE_PATH_PROTOCOL>(boot,loaded->DeviceHandle,EFI_DEVICE_PATH_PROTOCOL_GUID)))
        return false;
    auto *fs=protocol<EFI_SIMPLE_FILE_SYSTEM_PROTOCOL>(boot,loaded->DeviceHandle,
                                                       EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID);
    File *root=nullptr,*file=nullptr;
    if (!fs || !fs->OpenVolume || fs->OpenVolume(fs,&root)!=EFI_SUCCESS || !root ||
        !root->Close) return false;
    CHAR16 name[]={'S','B','2','R','O','M','.','D','A','T',0};
    bool ok=false;
    if (root->Open && root->Open(root,&file,name,EFI_FILE_MODE_READ|EFI_FILE_MODE_WRITE,0)==EFI_SUCCESS &&
        file && file!=root && file->Close) {
        ok=fillSlot(boot,*file,r);
        if (file->Close(file)!=EFI_SUCCESS) ok=false;
    }
    return root->Close(root)==EFI_SUCCESS && ok;
}
