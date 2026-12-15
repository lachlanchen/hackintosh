// SPDX-License-Identifier: GPL-2.0-only
#pragma once
extern "C" {
#include "oc_fbpt.h"
}

namespace orchard::cio2 {
struct Mode {
    unsigned port, lanes, hz, width, height, stride, slots;
};
constexpr Mode modes[]={
    {1,2,419200000,640,480,832,8}, {1,2,419200000,1280,960,1664,8},
    {0,4,360000000,800,600,1024,8}, {2,1,319200000,640,480,832,6},
    {1,2,419200000,2560,1920,3328,8}
};
constexpr unsigned maxMaps=3+8*(OCFullParts+2);
constexpr unsigned maxPages=3+8*(OCFullParts*OCPartPages+2);
static_assert(maxMaps==51 && maxPages==12499 && OC_CIO2_MAX_BUFS==8 &&
              OC_CIO2_SLOTS*OC_CIO2_MAX_LOPS*sizeof(fbpt_entry)==4096);

// Independent of the descriptor producer. Only called on a stopped, private
// ring after a second walk of every command and validation of the storage.
inline bool table(const oc_cio2 &r,const Mode &m) {
    const unsigned bytes=m.stride*m.height, pages=(bytes+4095)/4096;
    const unsigned parts=bytes>2097152 ? OCFullParts : 1, lists=pages/1024+1;
    if (r.running || r.next_slot || r.errors || r.frames || r.live_error ||
        r.port!=m.port || r.lanes!=m.lanes || r.link_freq!=m.hz ||
        r.width!=m.width || r.height!=m.height || r.bpl!=m.stride || r.frame_bytes!=bytes ||
        r.pages!=pages || r.lops!=lists || r.nbuf!=m.slots || r.segmented!=(parts>1)) return false;
    const auto page=[](const oc_dma &b,unsigned i=0) { return uint32_t(b.pa[i]>>12); };
    const auto list=[](const oc_dma &b) { return reinterpret_cast<const uint32_t *>(b.va); };
    const uint32_t pad=page(r.dummy_page), fallback=page(r.dummy_lop);
    for (unsigned i=0;i<1024;++i)
        if (list(r.dummy_lop)[i]!=pad || list(r.dummy_page)[i]) return false;
    const auto entries=reinterpret_cast<const fbpt_entry *>(r.fbpt.va);
    for (unsigned s=0;s<OC_CIO2_SLOTS;++s) {
        for (unsigned i=0;i<OC_CIO2_MAX_LOPS;++i) {
            const fbpt_entry &e=entries[s*OC_CIO2_MAX_LOPS+i];
            const bool armed=s<m.slots;
            const uint32_t expected=!armed ? 0 : i<lists ? page(r.lop[s][i]) : fallback;
            if (e.lop_page_addr!=expected) return false;
            if (armed && i==1) {
                if (e.second.timestamp || e.second.num_of_bytes || e.second.num_of_pages!=pages ||
                    e.second.last_page_available_bytes!=((bytes-1)&4095)) return false;
            } else if (e.first.ctrl!=(armed && !i ? 7u : 0u) || e.first.cur_line_num ||
                       e.first.frame_num || e.first.first_page_offset) return false;
        }
        if (s>=m.slots) continue;
        for (unsigned i=0;i<lists*1024;++i) {
            uint32_t expected=pad;
            if (i<pages) {
                const unsigned part=parts>1 ? i/OCPartPages : 0;
                expected=part ? page(r.tail[s][part-1],i%OCPartPages) : page(r.buf[s],i);
            }
            if (list(r.lop[s][i/1024])[i%1024]!=expected) return false;
        }
    }
    return true;
}

// Sort a separate PFN array in place. No recursion, per-page allocations or
// quadratic all-pairs scan of the 12,499-page full-field ring.
inline bool distinct(uint32_t *p,unsigned count) {
    if (!p || !count || count>maxPages) return false;
    const auto sift=[p](unsigned i,unsigned n) {
        const uint32_t key=p[i];
        while (2*i+1<n) {
            unsigned j=2*i+1;
            if (j+1<n && p[j+1]>p[j]) ++j;
            if (p[j]<=key) break;
            p[i]=p[j];
            i=j;
        }
        p[i]=key;
    };
    for (unsigned i=count/2;i;--i) sift(i-1,count);
    for (unsigned n=count-1;n;--n) {
        const uint32_t last=p[0];
        p[0]=p[n];
        p[n]=last;
        sift(0,n);
        if (last==p[0]) return false;
    }
    return true;
}
}
