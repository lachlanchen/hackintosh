// SPDX-License-Identifier: MIT
// Preserve the measured *bounds*, not any device firmware. Vary holes
// while keeping both the rounded high water marks and tail counts fixed.
constexpr unsigned imemEnd=63*256, dmemEnd=89*256;
static void wideImage(Buffer &b,unsigned base,unsigned origin,unsigned shortCode,unsigned hole) {
    const unsigned code=imemEnd-origin-shortCode;
    const unsigned table=dmemEnd-64-76, data=table-hole;
    const unsigned mem=base+48+code;
    assert(base+48+code+data<=b.size() && data>=128 && code>512);
    std::memmove(b.data()+mem,b.data()+base+48+512,128);
    for (unsigned i=512;i<code;++i) b.at(base+48+i)=uint8_t(i*23+(i>>4));
    for (unsigned i=128;i<data;++i) b.at(mem+i)=uint8_t(i*31+(i>>5));
    dword(b,base,code+data);
    dword(b,base+4,code+data);
    dword(b,base+8,origin+4);
    dword(b,base+16,origin);
    dword(b,base+20,code);
    dword(b,base+32,code-256);
    dword(b,base+36,code);
    dword(b,base+44,data);
    dword(b,mem+40,table);
    dword(b,mem+44,512);
    dword(b,mem+48,table+64);
    dword(b,mem+52,640);
    word(b,mem+60,73);
    word(b,init+22,62);
    word(b,init+26,73);
    word(b,512+62,0);
    for (unsigned j=73;j<76;++j) b.at(640+j)=0;
}
