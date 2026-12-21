// SPDX-License-Identifier: MIT
// Only generated images enter these two upstream parsers. Deliberately
// distinguish a directory hit from agreement about its payloads.
static Buffer directoryFixture(unsigned gap, bool both, unsigned n, bool repeated) {
    assert(gap >= primary && gap % 512 == 0);
    auto b=romFixture(0,gap,false,both,n);
    const unsigned bank=primary+gap;
    const unsigned trailer=bank+primary+(repeated ? 512 : 0);
    b.resize(trailer+512);
    // EFI: public span for pointer correction, private span to next header.
    word(b,primary+2,gap/512);
    dword(b,primary+4,0xef1);
    word(b,primary+10,0x8664);
    word(b,primary+22,128);
    dword(b,primary+npde,0x4544504e);
    word(b,primary+npde+8,gap/512);
    word(b,init+20,512);
    std::memcpy(b.data()+512,b.data()+bank+512,64);
    // The direct offsets in the EFI image are not descriptors. Force
    // nvgpu to consult the extended address for each actual descriptor.
    dword(b,primary+app,2);
    if (both) dword(b,primary+preos,2);
    b.at(bank+pcir+21)=0;
    auto auxiliary=[&](unsigned pos,bool end) {
        if (pos!=bank) image(b,pos,end ? 0x70 : 0xe0,1,end,false);
        word(b,pos,0x4e56);
        dword(b,pos+pcir,0x5344504e);
        word(b,pos+pcir+6,end ? 0 : 0x1c00);
        b.at(pos+pcir+15)=0;
    };
    auxiliary(bank,false);
    if (repeated) auxiliary(bank+primary,false);
    auxiliary(trailer,true);
    dword(b,version,0x86066200);
    b.at(version+4)=1;
    checksum(b,0,primary);
    return b;
}
