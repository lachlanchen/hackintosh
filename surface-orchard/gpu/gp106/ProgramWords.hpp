// SPDX-License-Identifier: MIT
#pragma once
#if defined(KERNEL) && !defined(ORCHARD_GP106_NESTED)
#error "Only the separate nested object may build the GP106 program transcript"
#endif
#include "DevinitLayout.hpp"

namespace orchard::vbios::devinit {
// Shared by the generated replay, private byte comparison and nested
// transcript. This covers just the app, never the BIT table/script tails.
template<class Emit>
bool programWords(firmware::Bytes input,const Application &app,placement::Limits limits,Emit emit) {
    using placement::block;
    Footprint footprint{};
    if (input.size>maxBytes || !app.boot.offset ||
        !input.has(app.boot.offset,app.boot.bytes) || !input.has(app.code.offset,app.code.bytes) ||
        !input.has(app.data.offset,app.data.bytes) ||
        app.boot.offset+app.boot.bytes!=app.code.offset ||
        app.code.offset+app.code.bytes>app.data.offset ||
        (limits.instructions|limits.data)&(block-1) ||
        limits.instructions>placement::addressLimit || limits.data>placement::addressLimit ||
        !placement::program(app,limits,footprint)) return false;

    constexpr uint32_t increment=1u<<24, secure=1u<<28;
    auto segment=[&](Extent src,uint32_t dst,uint32_t end,bool code,bool protectedCode) {
        if (!emit(code ? Step::instructionMode : Step::dataMode,
                  increment|dst|(protectedCode ? secure : 0))) return false;
        for (uint32_t i=0;i<end-dst;i+=4) {
            if (code && !(i%block) && !emit(Step::tag,(dst+i)/block)) return false;
            uint32_t word=0;
            // Never read the next record to pad the end of a code block
            // or a short data word in the generated DMEM variant.
            for (unsigned j=0;j<4 && i+j<src.bytes;++j)
                word|=uint32_t(input.p[src.offset+i+j])<<(8*j);
            if (!emit(code ? Step::instruction : Step::data,word)) return false;
        }
        return true;
    };
    const auto split=app.imem+app.boot.bytes;
    return segment(app.boot,app.imem,split,true,false) &&
           segment(app.code,split,footprint.instructionEnd,true,true) &&
           segment(app.data,app.dmem,footprint.dataEnd,false,false);
}
}
