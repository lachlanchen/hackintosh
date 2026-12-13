// SPDX-License-Identifier: MIT
#include "GrBound.hpp"
#include "GrTable.hpp"

namespace orchard::pascal::gr::bound {
namespace {
constexpr unsigned context=program::contextBegin, bundle=program::bundleBegin, methods=program::methodsBegin;
constexpr Field options[]={
    {0x418c6c,1}, {0x41980c,0x10}, {0x41be08,4},
    {0x4064c0,0x80000000}, {0x405800,0x08000000}, {0x419c00,8}
};
constexpr unsigned flags=sizeof(options)/sizeof(*options);
constexpr uint32_t timeoutKey=0x404154;

Op operation(const program::Step &s) {
    if (s.action==program::Action::idle) return {Kind::idle,0,0,0};
    if (s.action==program::Action::waitClear) return {Kind::waitClear,s.offset,s.value,0};
    return {Kind::store,s.offset,0,s.value};
}
}

bool Sequence::start(const Source &s) {
    *this={};
    if (!s.tables || !s.program || !s.routing || !s.patch || s.timeout==UINT32_MAX ||
        !s.generation || s.generation!=s.routing->image.generation ||
        !consistent(s.routing->first,s.routing->second,s.routing->image) ||
        !program::matches(*s.tables,*s.program)) return false;
    const auto &t=s.routing->image.topology;
    Workspace w{};
    Requirements req{};
    if (t.gpcs!=2 || t.count[0]!=5 || t.count[1]!=5 ||
        !requirements(t,req) || !workspace(t,s.bytes,w) || !verify(t,w.buffers,*s.patch)) return false;
    source_=s;
    pairs_=req.patchPairs;
    routes_=s.routing->image.count;
    count_=program::steps-context+pairs_+routes_+flags+8;
    return true;
}

bool Sequence::next(Op &out) {
    if (at_>=count_) return false;
    const auto &s=source_;
    const auto &table=s.program->events;
    const auto &routing=s.routing->image;
    unsigned i=at_++;
    // Consume one span at a time. The caller must establish FECS bind
    // before this span and cannot request a save until after final idle.
    auto take=[&](unsigned length) {
        if (i<length) return true;
        i-=length;
        return false;
    };
    if (take(1)) out={Kind::mcGate,0,0,0};
    else if (take(bundle-context)) out=operation(table[context+i]);
    else if (take(1)) out={Kind::idle,0,0,0};
    else if (take(1)) out={Kind::saveAndClear,timeoutKey,UINT32_MAX,0};
    else if (take(pairs_)) {
        const auto p=*s.patch+8*i;
        out={Kind::store,::orchard::gr::word(p),0,::orchard::gr::word(p+4)};
    } else if (take(flags)) {
        const Field f=options[i];
        out={Kind::modify,f.key,f.value,f.value};
    } else if (take(routes_)) {
        const Field f=routing.fields[i];
        out={Kind::store,f.key,0,f.value};
    } else if (take(1)) out={Kind::idle,0,0,0};
    else if (take(methods-bundle)) out=operation(table[bundle+i]);
    else if (take(1)) out={Kind::store,timeoutKey,0,s.timeout};
    else if (take(program::steps-methods)) out=operation(table[methods+i]);
    else if (take(1)) out={Kind::mcGate,0,0,1};
    else if (take(1)) out={Kind::modify,0x419a3c,0x14,0};
    else out={Kind::idle,0,0,0};
    return true;
}
}
