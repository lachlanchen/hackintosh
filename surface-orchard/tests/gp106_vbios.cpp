#include "../gpu/gp106/DevinitLayout.hpp"
#if defined(ORCHARD_SAVED_SHADOW) || defined(ORCHARD_NVDRIVER_REFERENCE)
#include "../gpu/gp106/DirectWords.hpp"
#endif
#ifdef ORCHARD_SAVED_SHADOW
#include "../tools/gp106_saved_window.hpp"
#include "../gpu/gp106/ProgramWords.hpp"
#endif
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "gp106_pmu.inc"
#if defined(ORCHARD_COLD_BANK) || defined(ORCHARD_BANK_REPLAY)
#include "../gpu/gp106/BankReference.hpp"
#include <CommonCrypto/CommonDigest.h>
#endif
#ifdef ORCHARD_PMU_SEQUENCE
#include "../gpu/gp106/PmuSequence.hpp"
#endif

using namespace orchard::vbios;
using Buffer = std::vector<uint8_t>;
#ifdef ORCHARD_VBIOS_REFERENCE
extern "C" void vbios_reference(const uint8_t *, uint32_t, uint32_t *);
#endif
#ifdef ORCHARD_VBIOS_NVGPU
extern "C" void nvgpu_reference(const uint8_t *, uint32_t, uint32_t, uint32_t *);
extern "C" void nvgpu_directory(const uint8_t *, uint32_t, uint32_t *);
extern "C" uint64_t nvgpu_version(const uint8_t *, uint32_t);
#endif

namespace {
constexpr unsigned primary = 4096, bit = 128, version = 256, init = 288, falcon = 352;
constexpr unsigned directory = 768, app = 1024, preos = 2304, npde = 96, pcir = 64;
void word(Buffer &b, unsigned at, unsigned v) {
    b.at(at) = uint8_t(v);
    b.at(at + 1) = uint8_t(v >> 8);
}
void dword(Buffer &b, unsigned at, uint32_t v) {
    word(b, at, v);
    word(b, at + 2, v >> 16);
}
void checksum(Buffer &b, unsigned off, unsigned size) {
    uint8_t sum = 0;
    for (unsigned i = 0; i < size; ++i) sum += b.at(off + i);
    b.at(off + size - 1) -= sum;
}
void image(Buffer &b, unsigned base, uint8_t type, unsigned blocks, bool last, bool extend) {
    const unsigned d = base + pcir;
    word(b, base, type == 0xe0 ? 0x4e56 : 0xaa55);
    word(b, base + 24, pcir);
    dword(b, d, type == 0xe0 ? 0x5344504e : 0x52494350);
    dword(b, d + 4, 0x1c2010de);
    word(b, d + 10, 24);
    b.at(d + 15) = 3;
    word(b, d + 16, extend ? 1 : blocks);
    b.at(d + 20) = type;
    b.at(d + 21) = (last != extend) ? 128 : 0;
    if (extend) {
        dword(b, base + npde, 0x4544504e);
        word(b, base + npde + 8, blocks);
        b.at(base + npde + 10) = last ? 128 : 0;
    }
}
void token(Buffer &b, unsigned prefix, unsigned i, char key, unsigned ver, unsigned bytes, unsigned offset) {
    const unsigned ptr = prefix + bit + 12 + i * 6;
    b.at(ptr) = key;
    b.at(ptr + 1) = ver;
    word(b, ptr + 2, bytes);
    word(b, ptr + 4, offset);
}
void descriptor(Buffer &b, unsigned at, unsigned n, bool main) {
    const unsigned start = 0x100 * n;
    const unsigned boot = 256, code = 256 + n * 4, data = 128;
    const unsigned gap = (n % 7) * 4;
    dword(b, at, boot + code + gap + data);
    dword(b, at + 4, boot + code + gap + data);
    dword(b, at + 8, start + 4);
    dword(b, at + 12, 4);
    dword(b, at + 16, start);
    dword(b, at + 20, boot + code);
    dword(b, at + 24, 0);
    dword(b, at + 28, boot);
    dword(b, at + 32, code);
    dword(b, at + 36, boot + code + gap);
    dword(b, at + 40, 0);
    dword(b, at + 44, data);
    for (unsigned i = 0; i < boot + code; ++i)
        b.at(at + 48 + i) = uint8_t((i * 7 + n) ^ (i >> 3));
    const unsigned mem = at + 48 + boot + code + gap;
    for (unsigned i = 96; i < data; ++i) b.at(mem + i) = uint8_t(i + n + 1);
    dword(b, mem + 4, main ? 0x01080401 : 0x00080401);
    if (!main) return;
    dword(b, mem + 8, 1);
    dword(b, mem + 12, 32);
    word(b, mem + 32, 1);
    word(b, mem + 34, 56);
    dword(b, mem + 40, 1024 + 4 * n);
    dword(b, mem + 48, 2048 + 4 * n);
    word(b, mem + 60, 76);
}

Buffer romFixture(unsigned prefix, unsigned gap, bool extend, bool both, unsigned n) {
    const unsigned logical = gap ? primary : 0, phys = prefix + logical + gap;
    Buffer b(phys + primary);
    image(b, prefix, 0, 8, !gap, extend);
    if (gap) {
        image(b, prefix + primary, 3, gap / 512, false, false);
        image(b, phys, 0xe0, 8, true, extend);
    }
    std::memcpy(b.data() + prefix + bit, "\xff\xb8" "BIT\0\x00\x01\x0c\x06\x03", 11);
    checksum(b, prefix + bit, 12);
    token(b, prefix, 0, 'i', 2, 5, version);
    token(b, prefix, 1, 'I', 1, 28, init);
    token(b, prefix, 2, 'p', 2, 4, falcon);
    dword(b, prefix + version, 0x86061234);
    b.at(prefix + version + 4) = 7;
    word(b, prefix + init + 20, logical + 512);
    word(b, prefix + init + 22, 64);
    word(b, prefix + init + 24, 640);
    word(b, prefix + init + 26, 76);
    for (unsigned i = 0; i < 64; ++i) b.at(phys + 512 + i) = uint8_t(i + 1);
    for (unsigned i = 0; i < 76; ++i) b.at(prefix + 640 + i) = uint8_t(i * 3);
    dword(b, prefix + falcon, logical + directory);
    const unsigned d = phys + directory;
    b.at(d) = 1;
    b.at(d + 1) = 6;
    b.at(d + 2) = 6;
    b.at(d + 3) = both ? 2 : 1;
    b.at(d + 4) = 1;
    b.at(d + 5) = 48;
    b.at(d + 6) = 4;
    b.at(d + 7) = 1;
    dword(b, d + 8, logical + app);
    descriptor(b, phys + app, n, true);
    if (both) {
        b.at(d + 12) = 1;
        b.at(d + 13) = 1;
        dword(b, d + 14, logical + preos);
        descriptor(b, phys + preos, 17, false);
    }
    checksum(b, prefix, primary);
    return b;
}

#include "gp106_devinit.inc"
#if defined(ORCHARD_SAVED_SHADOW) || defined(ORCHARD_NVDRIVER_REFERENCE) || defined(ORCHARD_GP106_NESTED)
#include "gp106_nested.inc"
#endif
#if defined(ORCHARD_COLD_BANK) || defined(ORCHARD_BANK_REPLAY)
#include "gp106_directory.inc"
#endif
#ifdef ORCHARD_NVDRIVER_REFERENCE
#include "gp106_nvdriver.inc"
#endif
#ifdef ORCHARD_DMEM_WORDS
#include "gp106_dmem.inc"
#endif

constexpr size_t boardBytes = 0x90000;

bool boardLayout(const Layout &layout, size_t bytes) {
    if (bytes != boardBytes || layout.primary.offset ||
        !layout.version || layout.version == UINT32_MAX) return false;
    const auto need = di::placement::minimum(layout, bool(layout.preos.boot.bytes));
    return need.imem && need.dmem;
}

void compare(const Buffer &b, unsigned prefix, unsigned gap, bool both, unsigned n) {
    Layout out{};
    const unsigned base = gap ? prefix + primary + gap : prefix;
    assert(inspect({b.data(), b.size()}, out) == Result::layoutOnly);
    assert(out.primary.offset == prefix && out.primary.bytes == primary);
    assert(out.images == (gap ? 3u : 1u));
    assert(out.extension.offset == (gap ? base : 0) && out.extension.bytes == (gap ? primary : 0));
    assert(out.bit.offset == prefix + bit && out.bit.bytes == 30);
    assert(out.version == 0x86061234 && out.oem == 7);
    assert(boardLayout(out, boardBytes) == !prefix);
    assert(!boardLayout(out, boardBytes - 1) && !boardLayout(out, boardBytes + 1));
    Layout changed = out;
    changed.version = 0;
    assert(!boardLayout(changed, boardBytes));
    changed.version = UINT32_MAX;
    assert(!boardLayout(changed, boardBytes));
    changed = out;
    (both ? changed.preos : changed.devinit).imem = 1;
    assert(!boardLayout(changed, boardBytes));
    assert(out.tables.offset == base + 512 && out.tables.bytes == 64);
    assert(out.scripts.offset == prefix + 640 && out.scripts.bytes == 76);
    assert(out.directory.offset == base + directory && out.directory.bytes == (both ? 18u : 12u));
    assert(out.devinit.boot.offset == base + app + 48 && out.devinit.boot.bytes == 256);
    assert(out.devinit.code.bytes == 256 + n * 4 && out.devinit.data.bytes == 128);
    assert(out.devinit.imem == n * 256 && out.devinit.dmem == 0 && out.devinit.entry == n * 256 + 4);
    assert(out.tableBase == 1024 + 4 * n && out.scriptBase == 2048 + 4 * n);
    assert(out.preos.boot.bytes == (both ? 256u : 0u));
    for (bool pre : {false, true}) {
        const auto need=di::placement::minimum(out,pre);
        if (pre && !both) {
            assert(!need.imem && !need.dmem);
            continue;
        }
        assert(need.imem==(pre ? 20 : n+(n ? 3 : 2)) && need.dmem==9);
        di::Plan check{};
        const orchard::firmware::Bytes rom{b.data(),b.size()};
        assert(di::size(rom,config(need.imem,need.dmem),pre,check)==di::Result::fits);
        assert(di::size(rom,config(need.imem-1,need.dmem),pre,check)==di::Result::badPlacement);
        assert(di::size(rom,config(need.imem,need.dmem-1),pre,check)==di::Result::badPlacement);
        assert(!check.init.instructionEnd && !check.preos.dataEnd);
    }
    compareTrace(b, prefix, base, both, n);
#ifdef ORCHARD_VBIOS_NVGPU
    uint32_t nv[20]{};
    nvgpu_reference(b.data(), base + app, both ? base + preos : 0, nv);
    for (unsigned i = 0; i < 2; ++i) {
        const Application &a = i ? out.preos : out.devinit;
        const uint32_t fields[] = {a.boot.offset, a.boot.bytes, a.code.offset, a.code.bytes,
            a.data.offset, a.data.bytes, a.entry, a.imem, a.dmem};
        assert(!std::memcmp(fields, nv + i * 9, sizeof(fields)));
    }
    assert(nv[18] == out.tableBase && nv[19] == out.scriptBase);
#endif
#ifdef ORCHARD_VBIOS_REFERENCE
    uint32_t ref[34]{};
    vbios_reference(b.data() + prefix, unsigned(b.size()) - prefix, ref);
    const uint32_t values[] = {out.primary.bytes, gap ? out.extension.offset - prefix : 0,
        out.extension.bytes, out.images, out.bit.offset - prefix, out.version, out.oem,
        out.tables.offset - prefix, out.tables.bytes, out.scripts.offset - prefix, out.scripts.bytes,
        out.directory.offset - prefix, out.directory.bytes, out.bit.bytes};
    assert(!std::memcmp(values, ref, sizeof(values)));
    for (unsigned i = 0; i < 2; ++i) {
        const Application &a = i ? out.preos : out.devinit;
        const unsigned off = a.boot.bytes ? prefix : 0;
        const uint32_t fields[] = {a.boot.offset - off, a.boot.bytes, a.code.offset - off, a.code.bytes,
            a.data.offset - off, a.data.bytes, a.entry, a.args, a.imem, a.dmem};
        assert(!std::memcmp(fields, ref + 14 + i * 10, sizeof(fields)));
    }
#endif
}

unsigned rejected = 0;
Result refuse(const uint8_t *bytes, size_t size) {
    Layout out{};
    std::memset(&out, 0x55, sizeof(out));
    Result result = inspect({bytes, size}, out);
    assert(result != Result::layoutOnly);
    assert(!out.primary.bytes && !out.images && !out.bit.offset && !out.oem && !out.scripts.bytes &&
           !out.devinit.code.offset && !out.devinit.entry && !out.preos.data.bytes && !out.preos.dmem);
    ++rejected;
    return result;
}

void invalid() {
    const Buffer b = romFixture(0, 0, true, true, 0);
    auto expect = [&b](unsigned at, uint32_t v, unsigned len, Result why) {
        Buffer bad = b;
        for (unsigned k = 0; k < len; ++k) bad.at(at + k) = uint8_t(v >> (k * 8));
        checksum(bad, 0, primary);
        assert(refuse(bad.data(), bad.size()) == why);
    };
    assert(refuse(nullptr, 512) == Result::malformed);
    assert(refuse(b.data(), maxBytes + 1) == Result::malformed);
    expect(0, 0, 1, Result::malformed);
    expect(0x18, 0xffff, 2, Result::malformed);
    expect(pcir, 0, 1, Result::malformed);
    expect(pcir + 4, 0x1234, 2, Result::wrongDevice);
    expect(pcir + 6, 0x1c60, 2, Result::wrongDevice);
    expect(pcir + 15, 2, 1, Result::wrongDevice);
    expect(pcir + 10, 1, 2, Result::malformed);
    expect(pcir + 16, 0, 2, Result::malformed);
    expect(npde + 8, 0, 2, Result::malformed);
    expect(npde + 8, 9, 2, Result::malformed);
    expect(npde + 10, 0, 1, Result::malformed);
    expect(bit, 0, 1, Result::missingBit);
    expect(bit + 6, 1, 1, Result::unsupportedBit);
    expect(bit + 9, 5, 1, Result::unsupportedBit);
    expect(bit + 11, 0, 1, Result::checksum);
    expect(bit + 13, 4, 1, Result::unsupportedBit);
    expect(bit + 14, 4, 2, Result::unsupportedBit);
    expect(bit + 19, 2, 1, Result::initData);
    expect(bit + 20, 27, 2, Result::initData);
    expect(bit + 25, 1, 1, Result::falconTable);
    expect(bit + 26, 3, 2, Result::falconTable);
    expect(bit + 28, version, 2, Result::unsupportedBit);
    expect(bit + 24, 'i', 1, Result::unsupportedBit);
    expect(bit + 24, 'x', 1, Result::missingBit);
    expect(init + 20, 12, 2, Result::initData);
    expect(init + 22, 0, 2, Result::initData);
    expect(init + 24, 513, 2, Result::initData);
    expect(init + 26, 0xffff, 2, Result::initData);
    expect(falcon, 0xffffffff, 4, Result::falconTable);
    expect(directory + 1, 2, 1, Result::falconTable);
    expect(directory + 2, 5, 1, Result::falconTable);
    expect(directory + 3, 0, 1, Result::falconTable);
    expect(directory, 2, 1, Result::falconTable);
    expect(directory + 4, 2, 1, Result::falconTable);
    expect(directory + 5, 60, 1, Result::falconTable);
    expect(directory + 6, 9, 1, Result::application);
    expect(directory + 7, 2, 1, Result::falconTable);
    expect(directory + 8, 0xffffffff, 4, Result::application);
    expect(directory + 12, 4, 1, Result::ambiguous);
    expect(directory + 13, 2, 1, Result::falconTable);
    expect(directory + 14, app, 4, Result::application);
    for (unsigned i = 0; i <= 44; i += 4)
        expect(app + i, 0xffffffff, 4, Result::application);
    expect(app, 0x003c0201, 4, Result::application);
    expect(app + 4, 641, 4, Result::application);
    expect(app + 20, 511, 4, Result::application);
    expect(app + 28, 0, 4, Result::application);
    expect(app + 36, 511, 4, Result::application);
    expect(app + 44, 0, 4, Result::application);
    const unsigned mem = app + 48 + 512;
    for (unsigned i : {4u, 5u, 6u, 7u, 8u, 12u, 32u, 34u, 40u, 48u, 60u})
        expect(mem + i, 0xff, 1, Result::application);
    expect(mem + 12, 4, 4, Result::application);
    expect(mem + 40, 64, 4, Result::application);
    expect(mem + 48, 1028, 4, Result::application);
    expect(mem + 48, 0xfffffffc, 4, Result::application);

    Buffer bad = b;
    bad.at(3200) ^= 1;
    assert(refuse(bad.data(), bad.size()) == Result::checksum);
    bad = b;
    bad.insert(bad.end(), b.begin(), b.end());
    assert(refuse(bad.data(), bad.size()) == Result::ambiguous);
    bad = b;
    std::memcpy(bad.data() + 570, bad.data() + bit, 12);
    checksum(bad, 0, primary);
    assert(refuse(bad.data(), bad.size()) == Result::ambiguous);
    bad = b;
    token(bad, 0, 2, 'i', 1, 5, 378);
    checksum(bad, 0, primary);
    assert(refuse(bad.data(), bad.size()) == Result::ambiguous);
    bad = romFixture(0, 512, true, true, 1);
    word(bad, init + 24, primary - 6);
    checksum(bad, 0, primary);
    assert(refuse(bad.data(), bad.size()) == Result::initData);
    bad = romFixture(512, 1536, true, true, 1);
    for (size_t len = 0; len < bad.size(); ++len) refuse(bad.data(), len);
}

void requirements(const Layout &layout, bool pre) {
    const auto need=di::placement::minimum(layout,pre);
    const char *name = pre ? "DEVINIT + PRE_OS" : "DEVINIT";
    if (!need.imem || !need.dmem) {
        std::printf("%s: unsupported direct placement.\n", name);
        return;
    }
    std::printf("%s: requires at least %u IMEM and %u DMEM blocks of 256 bytes (capacity unknown).\n",
                name, need.imem, need.dmem);
}

#ifdef ORCHARD_REPLAY
// Use the same bytes twice. An E0 diagnostic must never turn a Span
// rejection into a usable DEVINIT plan, even on a well-formed directory.
Result replay(const Buffer &bytes, size_t n, Layout &out, bool verbose) {
    const orchard::firmware::Bytes input{bytes.data(), n};
    Layout strict{};
    const char *spanReason=nullptr, *proofReason=nullptr;
    uint32_t evidence=0;
    const auto first=inspectBoard(input,strict,spanReason);
    const auto second=inspectBoard(input,out,proofReason,&evidence);
    if (evidence) {
        assert(first==Result::wrongDevice && spanReason && proofReason);
        assert(!std::strcmp(spanReason,"extension-device") || !std::strcmp(spanReason,"extension-class"));
        assert(second!=Result::layoutOnly && !out.images && !out.devinit.code.bytes && !out.version);
    } else {
        assert(first==second && ((!spanReason && !proofReason) ||
               (spanReason && proofReason && !std::strcmp(spanReason,proofReason))));
    }
    if (verbose) {
        std::printf("Span: %s; Proof: %s; E0 category: 0x%02x. Offline only.\n",
                    spanReason ? spanReason : "layout",proofReason ? proofReason : "layout",evidence);
    }
    return second;
}

void replayChecks() {
    auto bytes=romFixture(0,512,true,true,1);
    const unsigned d=primary+512+pcir;
    const unsigned vendors[]={0,0x10de,0xffff,0x1234};
    const unsigned devices[]={0,0x1c20,0xffff,0x1c02};
    unsigned accepted=0,rejected=0;
    for (unsigned sig:{0x52494350u,0x5344504eu,0x53494752u}) {
        for (unsigned vendor:vendors) for (unsigned device:devices) for (unsigned kind:{0u,3u,2u}) {
            dword(bytes,d,sig);
            word(bytes,d+4,vendor);
            word(bytes,d+6,device);
            bytes[d+15]=uint8_t(kind);
            Layout out{};
            auto verdict=replay(bytes,bytes.size(),out,false);
            if (vendor==0x10de && device==0x1c20 && kind==3) {
                assert(verdict==Result::layoutOnly);
                ++accepted;
            } else {
                assert(verdict==Result::wrongDevice);
                ++rejected;
            }
        }
    }
    assert(accepted==3 && rejected==141);
    std::puts("Span/Proof replay: 144 synthetic E0 combinations; no new acceptance.");
}
#endif

int savedImage(bool board) {
    Buffer bytes(maxBytes + 1);
    const size_t n = std::fread(bytes.data(), 1, bytes.size(), stdin);
    if (std::ferror(stdin) || n > maxBytes) return 1;
    Layout out{};
#ifdef ORCHARD_REPLAY
    Result why = replay(bytes,n,out,true);
#else
    Result why = inspect({bytes.data(), n}, out);
#endif
    if (why != Result::layoutOnly) {
        const char *reason[] = {"image structure", "device mismatch", "ambiguous record",
            "checksum", "missing BIT data", "unsupported BIT", "initialization data",
            "Falcon directory", "program descriptor"};
        std::fprintf(stderr, "No supported GP106 layout: %s.\n", reason[unsigned(why)]);
        return 77;
    }
    if (board && !boardLayout(out, n)) {
        std::fputs("No supported full GP106 board layout or direct placement.\n", stderr);
        return 77;
    }
    std::printf("GP106 layout only: %u PCI images; BIOS %08x.%02x; DEVINIT %u+%u+%u bytes; "
                "tables %u, scripts %u, PREOS %s.\n", out.images, out.version, out.oem,
                out.devinit.boot.bytes, out.devinit.code.bytes, out.devinit.data.bytes,
                out.tables.bytes, out.scripts.bytes, out.preos.boot.bytes ? "listed" : "not listed");
    requirements(out, false);
    if (out.preos.boot.bytes) requirements(out, true);
    std::puts("No board identification, authenticity check, power-on test or CUDA result.");
    return 0;
}
}

#ifdef ORCHARD_GP106_NESTED
#include "gp106_nested_driver.inc"
#endif
#ifdef ORCHARD_BOARD_WINDOW
#include "gp106_board.inc"
#endif
#ifdef ORCHARD_PMU_PORT
#include "gp106_pmu_port.inc"
#endif
#ifdef ORCHARD_PMU_HOST
#include "gp106_pmu_host.inc"
#elif defined(ORCHARD_PMU_POLL)
#include "gp106_pmu_poll.inc"
#ifdef ORCHARD_PMU_DECODE
#include "gp106_pmu_decode.inc"
#endif
#endif

#ifdef ORCHARD_COLD_COPY
#if defined(ORCHARD_COLD_SURFACE) && !defined(ORCHARD_NESTED_COPY)
#include "gp106_wide.inc"
#endif
static Buffer coldFirmware() {
#ifdef ORCHARD_NESTED_COPY
    return syntheticNested();
#elif defined(ORCHARD_COLD_SURFACE)
    constexpr unsigned gap=8192, bank=primary+gap, bytes=40960, bios=400;
    auto image=directoryFixture(gap,false,0,true);
    image.insert(image.end()-1024,bytes-primary,0);
    word(image,bank+pcir+16,bytes/512);
    wideImage(image,bank+app,0,4,0);
    token(image,0,0,'i',2,25,version);
    word(image,version+23,0);
    image.at(bit+10)=4;
    token(image,0,3,'B',2,22,bios);
    std::memcpy(image.data()+bios,image.data()+version,5);
    checksum(image,bit,12);
    // Keep PRE_OS entirely in the primary, away from the long DEVINIT.
    const unsigned dir=bank+directory;
    image.at(dir+3)=2;
    image.at(dir+12)=image.at(dir+13)=1;
    dword(image,dir+14,preos);
    descriptor(image,preos,17,false);
    checksum(image,0,primary);
    image.resize(0x90000,0xff);
    return image;
#elif defined(ORCHARD_COLD_BANK)
    constexpr unsigned gap=8192, bank=primary+gap;
    auto image=directoryFixture(gap,true,1,true);
    // Preserve the four short DMEM tails exercised by cold-data.
    const auto data=bank+app+48+520;
    dword(image,bank+app+44,127);
    word(image,init+22,63);
    word(image,init+26,74);
    word(image,data+60,74);
    dword(image,bank+preos+44,125);
    // A status word precedes DEVINIT; both addresses are verified.
    image.at(data+7)=2;
    dword(image,data+8,3);
    dword(image,data+12,92);
    dword(image,data+16,1);
    dword(image,data+20,32);
    dword(image,data+44,512);
    dword(image,data+52,640);
    checksum(image,0,primary);
    image.resize(0x90000,0xff);
    return image;
#else
    return romFixture(0,512,true,true,1);
#endif
}
#ifdef ORCHARD_COLD_BANK
#ifdef ORCHARD_NESTED_COPY
// The generated nested catalog is in gp106_nested_driver.inc.
#elif defined(ORCHARD_COLD_SURFACE)
const orchard::vbios::BankReference orchard::vbios::surfaceCatalog=fixturePin(coldFirmware(),0x90000,true);
#include "gp106_surface.inc"
#else
const orchard::vbios::BankReference orchard::vbios::catalog=fixturePin(coldFirmware(),0x90000,true);
#endif
static void checkColdCatalog() {
    auto image=coldFirmware();
#if defined(ORCHARD_COLD_SURFACE) && !defined(ORCHARD_NESTED_COPY)
    const orchard::firmware::Bytes rom{image.data(),image.size()};
    checkSurfaceStructure(image);
    Trace t;
    for (auto capacity:{config(62,89),config(63,88)}) {
        t.sample.hwcfg=capacity;
        assert(di::replay(rom,true,t.sample,t)==di::Result::badPlacement && !t.count);
    }
    t.sample=first;
    assert(di::replay(rom,true,first,t)==di::Result::traceComplete && t.starts==2);
    std::printf("Surface cold service: 63/89 generated blocks, %u operations, two short-capacity refusals.\n",t.count);
#endif
    for (size_t off=0;off<image.size();off+=4096) {
        image.at(off+4095)^=1;
        Trace trace;
        assert(di::replay({image.data(),image.size()},true,first,trace)==di::Result::invalidImage);
        assert(!trace.count);
        image.at(off+4095)^=1;
    }
    std::puts("Cold bank: changes in all 144 aperture pages refused before reset.");
}
#endif
#include "gp106_cold_start.inc"
#endif
#ifdef ORCHARD_TEST_EFI_CACHE
void testCache(const uint8_t *input,size_t size,const uint8_t *observed,size_t bytes);
#ifdef ORCHARD_EFI_PACKING
#include "gp106_bank_fixture.inc"
#include "gp106_cache_packing.inc"
#endif
#endif
#if defined(ORCHARD_TEST_EFI_CACHE) || defined(ORCHARD_SAVED_SHADOW)
static Buffer cacheRecord() {
    auto b=romFixture(0,512,true,true,0);
    const unsigned bank=primary+512,trailer=bank+primary;
    b.resize(trailer+512);
    token(b,0,0,'i',2,25,version);
    dword(b,version,0x86066200);
    b[version+4]=1;
    word(b,version+23,0);
    word(b,init+22,62);
    word(b,init+26,73);
    word(b,bank+app+48+512+60,73); // DEVINIT also carries the script length
    checksum(b,0,primary);
    word(b,bank+pcir+6,0x1c00);
    b[bank+pcir+15]=b[bank+npde+10]=0;
    image(b,trailer,0x70,1,true,false);
    word(b,trailer,0x4e56);
    dword(b,trailer+pcir,0x5344504e);
    word(b,trailer+pcir+6,0);
    b[trailer+pcir+15]=0;
    const auto matches=[](const Buffer &v) { return surfaceCacheRecord({v.data(),v.size()}); };
    Layout unchanged{};
    assert(inspect({b.data(),b.size()},unchanged)==Result::wrongDevice && !unchanged.images);
    assert(matches(b));
    for (unsigned n=0;n<b.size();n+=512) assert(!surfaceCacheRecord({b.data(),n}));
    assert(!surfaceCacheRecord({nullptr,b.size()}));
    for (unsigned offset:{pcir+6,bit+11,bit+14,version+4,version+23,init+22,init+26,
                          bank+pcir+6,bank+pcir+15,bank+npde+10,trailer+pcir+4,trailer+pcir+6}) {
        auto bad=b;
        bad[offset]^=offset==bank+npde+10 ? 0x80 : 1; // last-image flag
        if (offset<primary) checksum(bad,0,primary);
        assert(!matches(bad));
    }
    auto extra=b;
    extra.resize(b.size()+512);
    image(extra,unsigned(b.size()),0,1,true,false);
    word(extra,unsigned(b.size())+pcir+6,0x1c21);
    assert(!matches(extra));
    word(extra,unsigned(b.size())+24,511);
    assert(!matches(extra));
#ifdef ORCHARD_EFI_CHAIN
    for (unsigned count=1;count<=6;++count) {
        auto v=b;
        v.resize(0x80000,0xff);
        for (unsigned n=0;n<count-1;++n) {
            const auto start=trailer+512*n;
            std::memset(v.data()+start,0,512);
            image(v,start,0xe0,1,false,false);
            word(v,start+pcir+6,0x1c00);
            v[start+pcir+15]=0;
        }
        const auto end=trailer+512*(count-1);
        std::memcpy(v.data()+end,b.data()+trailer,512);
        CacheGeometry size{9,9,9};
        const auto inspectCount=[&] { return surfaceCacheRecord({v.data(),v.size()},&size); };
        auto refused=[&] {
            size={9,9,9};
            assert(!inspectCount() && !size.banks && !size.init && !size.combined);
        };
        if (count==6) { refused(); continue; }
        assert(inspectCount() && size.banks==count && size.init==0x20009 && size.combined==0x140009);
        for (unsigned offset:{primary+pcir+20,bank,bank+pcir+6,end,end+pcir+20}) {
            v[offset]^=1;
            refused();
            v[offset]^=1;
        }
        if (count>1) {
            image(v,trailer,3,1,false,false);
            refused();
        }
    }
#endif
    return b;
}
#endif
#ifdef ORCHARD_SAVED_SHADOW
static bool shadowRecord(const Buffer &b,CacheGeometry &geometry,bool window=false) {
    return saved::record({b.data(),b.size()},geometry,window);
}

static void checkWordBounds() {
    Buffer b(1024);
    for (unsigned i=0;i<b.size();++i) b[i]=uint8_t(i);
    const orchard::firmware::Bytes file{b.data(),b.size()};
    Layout l{};
    l.primary={0,512};
    l.devinit.data.bytes=4;
    l.tables={101,7};
    l.scripts={507,3};
    l.tableBase=4;
    l.scriptBase=252;
    unsigned seen=0;
    const unsigned words[]={0x68676665,0x6c6b6a69,0xfefdfcfb};
    for (unsigned stop=1;stop<=4;++stop) {
        seen=0;
        const bool ok=di::directWords(file,l,256,[&](unsigned dst,uint32_t value) {
            assert(seen<3 && dst==(seen<2 ? 4+4*seen : 252) && value==words[seen]);
            return ++seen!=stop;
        });
        assert(ok==(stop==4) && seen==(stop==4 ? 3 : stop));
    }
    auto reject=[&](Layout bad,uint32_t capacity=256,unsigned bytes=512) {
        assert(!di::directWords({b.data(),bytes},bad,capacity,[](uint32_t,uint32_t) {
            assert(false); return false;
        }));
    };
    for (unsigned capacity:{0u,4u,255u,257u,65536u+256,UINT32_MAX}) reject(l,capacity);
    for (unsigned size:{0u,1u,511u}) reject(l,256,size);
    for (unsigned start:{0u,99u,101u,107u,509u,510u,511u,512u,UINT32_MAX}) {
        auto bad=l;
        bad.scripts.offset=start;
        reject(bad);
    }
    for (unsigned base:{0u,7u,8u,251u,253u,256u,UINT32_MAX}) {
        auto bad=l;
        bad.scriptBase=base;
        reject(bad);
    }
    auto bad=l;
    bad.scripts.bytes=UINT32_MAX;
    reject(bad);
    bad=l;
    bad.tables.bytes=0;
    reject(bad);
    bad=l;
    bad.primary.bytes=511;
    reject(bad);
    bad=l;
    bad.devinit.data.bytes=5;
    reject(bad);
    bad=l;
    bad.devinit.dmem=4;
    reject(bad);
}

static void checkProgramBounds() {
    // Start on an odd byte. The final instruction word is immediately
    // followed by data, which must not appear in the zero-filled block.
    Buffer b(1+256+4+4,0xaa);
    const orchard::firmware::Bytes file{b.data(),b.size()};
    const Application app{{1,256},{257,4},{261,4},256,0,256,252};
    const di::placement::Limits limits{768,256};
    using di::Step;
    std::vector<di::Operation> ops;
    assert(di::programWords(file,app,limits,[&](Step s,uint32_t v) {
        ops.push_back({s,v}); return true;
    }));
    assert(ops.size()==134);
    for (unsigned i=0;i<ops.size();++i) {
        const auto op=ops[i];
        switch (i) {
        case 0: assert(op.step==Step::instructionMode && op.value==0x01000100); break;
        case 1: assert(op.step==Step::tag && op.value==1); break;
        case 66: assert(op.step==Step::instructionMode && op.value==0x11000200); break;
        case 67: assert(op.step==Step::tag && op.value==2); break;
        case 132: assert(op.step==Step::dataMode && op.value==0x010000fc); break;
        case 133: assert(op.step==Step::data && op.value==0xaaaaaaaa); break;
        default: assert(op.step==Step::instruction && op.value==(i<=68 ? 0xaaaaaaaau : 0u));
        }
        unsigned count=0;
        assert(!di::programWords(file,app,limits,[&](Step,uint32_t) { return count++!=i; }));
        assert(count==i+1);
    }
    auto reject=[](orchard::firmware::Bytes input,const Application &a,di::placement::Limits lim) {
        assert(!di::programWords(input,a,lim,[](Step,uint32_t) { assert(false); return false; }));
    };
    for (size_t n=0;n<b.size();++n) reject({b.data(),n},app,limits);
    reject({nullptr,b.size()},app,limits);
    for (unsigned bad:{0u,1u,256u,512u,767u,769u,65792u,UINT32_MAX}) reject(file,app,{bad,256});
    for (unsigned bad:{0u,4u,255u,257u,65792u,UINT32_MAX}) reject(file,app,{768,bad});
    for (unsigned i=0;i<4;++i) {
        auto bad=app;
        if (i==0) bad.boot.offset++;
        if (i==1) bad.code.offset--;
        if (i==2) bad.data.offset--;
        if (i==3) bad.entry+=256;
        reject(file,bad,limits);
    }
}

static void checkNestedWords(const Buffer &base) {
    using namespace nested;
    CacheGeometry g{};
    for (unsigned mask=0;mask<32;++mask) {
        auto b=base;
        unsigned tableSet=0,scriptSet=0;
        for (unsigned i=0;i<5;++i) {
            const bool set=mask&(1u<<i);
            if (i<2) { b[table+1458+i]=set; tableSet+=set; }
            else { b[script+19925+i-2]=set; scriptSet+=set; }
        }
        for (unsigned i=0;i<60;++i) b[table+1460+i]=i<mask;
        checksum(b,0,bank);
        assert(shadowRecord(b,g) && g.words.available && g.words.firstDevinit);
        const auto &w=g.words;
        assert(w.table.bytes==2 && w.table.nonzero==tableSet && !w.table.claimed && !w.table.overlapsToken);
        assert(w.script.bytes==3 && w.script.nonzero==scriptSet && !w.script.claimed);
        assert(w.stagedOnly.bytes==60 && w.stagedOnly.nonzero==mask && !w.stagedOnly.claimed);
        assert(w.trailingZeros==40 && w.directCount==5347);
        assert(w.tags==63 && w.instructionWords==4032 && w.zeroWords==1 && w.dataWords==324);
    }
    auto b=base;
    // The last legal table byte can end exactly at the primary boundary;
    // that does not authorize looking into E0 for the rest of the word.
    for (const bool scripts:{false,true}) {
        b=base;
        const unsigned offset=bank-(scripts ? 19925 : 1458);
        word(b,init+(scripts ? 24 : 20),offset);
        dword(b,data+(scripts ? 52 : 44),offset);
        checksum(b,0,bank);
        checksum(b,bank,second-bank);
        assert(shadowRecord(b,g) && g.check==CacheGeometry::Check::measured);
        assert(!g.words.available && !g.words.table.bytes && !g.words.script.bytes);
    }
    b=base;
    word(b,init+20,script-1458);
    dword(b,data+44,script-1458);
    checksum(b,0,bank);
    checksum(b,bank,second-bank);
    assert(shadowRecord(b,g) && g.words.available);
    assert(g.words.table.claimed==2 && g.words.stagedOnly.claimed==60 && !g.words.script.claimed &&
           !g.words.directCount);

    b=base;
    b[bit+10]=5;
    token(b,0,4,'X',1,5,table+1459);
    checksum(b,bit,12);
    checksum(b,0,bank);
    assert(shadowRecord(b,g) && g.words.available && !g.words.directCount && g.words.table.overlapsToken &&
           g.words.stagedOnly.overlapsToken && !g.words.script.overlapsToken);

    b=base;
    b[data+7]=2;
    dword(b,data+8,3);
    dword(b,data+12,96);
    dword(b,data+16,1);
    dword(b,data+20,32);
    dword(b,data+104,0);
    checksum(b,bank,second-bank);
    assert(shadowRecord(b,g) && g.check==CacheGeometry::Check::measured &&
           !g.words.available && !g.words.firstDevinit);
    std::puts("Nested GP106: all 32 word tails, internal gap, E0 boundary, aliases and interface order checked.");
}

static void checkNested() {
    const auto b=nested::record();
    checkWordBounds();
    checkProgramBounds();
    checkNestedWords(b);
    CacheGeometry g{};
    assert(shadowRecord(b,g) && g.nested && g.opaquePreos && g.banks==2);
    assert(g.preosProgram.tags==3 && g.preosProgram.instructionWords==192 &&
           g.preosProgram.zeroWords==47 && g.preosProgram.dataWords==32);
    assert(g.biosData && g.init==0x3f0059 && g.combined==g.init &&
           g.check==CacheGeometry::Check::measured && g.conflicts==(tableTail|scriptTail|tableSpan));
    // A second app is addressed independently. Changing its data base must
    // not move DEVINIT or borrow the next byte to finish a partial word.
    constexpr auto desc=nested::bank+preos+24576;
    for (unsigned tail=0;tail<4;++tail) {
        auto moved=b;
        dword(moved,desc+40,256);
        dword(moved,desc+44,128-tail);
        checksum(moved,nested::bank,nested::second-nested::bank);
        assert(shadowRecord(moved,g) && g.opaquePreos && g.words.tags==63);
        assert(bool(g.conflicts&preosWord)==bool(tail));
        assert(g.preosProgram.tags==(tail ? 0u : 3u));
        assert(g.preosProgram.dataWords==(tail ? 0u : 32u));
    }
    for (unsigned field:{8u,16u,40u}) {
        auto bad=b;
        dword(bad,desc+field,field==8 ? 17*256+256 : field==16 ? 17*256+1 : 1);
        checksum(bad,nested::bank,nested::second-nested::bank);
        assert(shadowRecord(bad,g) && !g.combined && !g.preosProgram.tags);
    }
#ifdef ORCHARD_VBIOS_REFERENCE
    uint32_t ref[34]{};
    vbios_reference(b.data(),unsigned(b.size()),ref);
    assert(ref[0]==nested::bank && ref[1]==nested::bank && ref[2]==nested::second-nested::bank &&
           ref[3]==4 && ref[5]==0x86066200 && ref[6]==1 && ref[7]==nested::table &&
           ref[8]==1458 && ref[9]==nested::script && ref[10]==19925);
#endif
    auto mirror=b;
    mirror.insert(mirror.end(),b.begin(),b.begin()+0x10000);
    assert(shadowRecord(mirror,g,true) && g.nested && g.opaquePreos);
    auto changed=b;
    changed[nested::preData+4]=1;
    checksum(changed,nested::bank,nested::second-nested::bank);
    assert(shadowRecord(changed,g) && !g.opaquePreos && g.check==CacheGeometry::Check::measured);
    const unsigned limits[]={0,nested::bank,nested::second,nested::trailer,nested::efi,nested::efi+132*512};
    unsigned refused=0;
    for (unsigned i=0;i<5;++i) {
        const auto pos=limits[i],bytes=limits[i+1]-pos;
        for (auto field:{0u,24u,pcir+6,pcir+10,pcir+12,pcir+14,pcir+16,pcir+20,pcir+21,
                         npde,npde+4,npde+6,npde+8,npde+10,bytes-1}) {
            if (i==3 && field>=npde && field!=bytes-1) continue;
            changed=b;
            changed[pos+field]^=1;
            if (field!=bytes-1) checksum(changed,pos,bytes);
            assert(!shadowRecord(changed,g) && !g.nested && !g.init);
            ++refused;
        }
    }
    changed=b;
    image(changed,0x70000,3,1,true,false);
    assert(!shadowRecord(changed,g) && !g.banks);
    changed=b;
    changed.insert(changed.begin(),512,0);
    changed.resize(b.size());
    assert(!shadowRecord(changed,g));
    for (unsigned n:{512u,nested::bank,nested::second,nested::trailer,nested::efi,0x80000u-512})
        assert(!surfaceCacheRecord({b.data(),n},&g) && !g.init);
    std::printf("Nested GP106: five generated spans, %u corruptions, extra EFI, prefix and truncations refused.\n",refused);
}

static void checkShadow() {
    constexpr unsigned bank=primary+512,n=60,mem=bank+app+48+512+4*(n+n%7);
    const auto first=cacheRecord();
    CacheGeometry g{9,9,9};
    assert(shadowRecord(first,g) && !g.banks && !g.init && !g.combined);
    auto cut=first;
    // Even a complete private chain cannot supply a missing public span.
    word(cut,pcir+16,0x80000/512);
    checksum(cut,0,primary);
    assert(!shadowRecord(cut,g) && !g.banks && !g.init && !g.combined);
    cut.resize(0x80000,0xff);
    assert(shadowRecord(cut,g) && g.banks==1 && g.init==0x20009);
    for (unsigned count=1;count<=5;++count) {
        auto b=first;
        descriptor(b,bank+app,n,true);
        word(b,mem+60,73);
        dword(b,mem+48,88*256);
        for (unsigned i=1;i<count;++i) {
            const unsigned pos=unsigned(b.size()-512);
            b.insert(b.end()-512,512,0);
            image(b,pos,0xe0,1,false,false);
            word(b,pos+pcir+6,0x1c00);
            b[pos+pcir+15]=0;
        }
        const auto tail=b.size()-512;
        // Nouveau fetches at least a 4 KiB header at each new image.
        // A complete chain is not evidence of the size of the backing ROM.
        b.resize(tail+4096,0xff);
#ifdef ORCHARD_VBIOS_REFERENCE
        uint32_t ref[34]{};
        vbios_reference(b.data(),unsigned(b.size()),ref);
        assert(ref[0]==primary && ref[1]==bank && ref[2]==primary && ref[3]==count+3 &&
               ref[5]==0x86066200 && ref[6]==1 && ref[8]==62 && ref[10]==73);
#endif
        assert(shadowRecord(b,g) && !g.banks && !g.init && !g.combined);
        for (unsigned size:{0x80000u,0x90000u}) {
            b.resize(size,0xff);
            assert(shadowRecord(b,g) && g.banks==count && g.init==0x3f0059);
            if (size==0x80000) {
                assert(!shadowRecord(b,g,true));
                auto repeat=b;
                repeat.insert(repeat.end(),b.begin(),b.begin()+0x10000);
                assert(!shadowRecord(repeat,g));
                assert(shadowRecord(repeat,g,true) && g.banks==count && g.init==0x3f0059);
                for (unsigned at:{0u,1u,2u,63u,4096u,32768u,65535u}) {
                    repeat[0x80000+at]^=1;
                    assert(!shadowRecord(repeat,g,true) && !g.banks && !g.init && !g.combined);
                    repeat[0x80000+at]^=1;
                }
                std::memcpy(repeat.data()+0x40000,repeat.data(),0x40000);
                assert(!shadowRecord(repeat,g,true));
            } else assert(shadowRecord(b,g,true) && g.banks==count);
            for (size_t offset:{size_t(pcir+6),size_t(bank+pcir+6),tail+pcir+20}) {
                b[offset]^=1;
                assert(!shadowRecord(b,g) && !g.banks && !g.init && !g.combined);
                b[offset]^=1;
                assert(shadowRecord(b,g) && g.banks==count);
            }
        }
        b.resize(tail);
        assert(!shadowRecord(b,g) && !g.banks && !g.init && !g.combined);
    }
    std::puts("Surface cache: 5 short chains, 11 full windows and 36 refusals. Generated only.");
    std::puts("GP106: 5 mirrored windows; 35 changed tail bytes and ambiguous banks rejected.");
}

static int savedShadow(bool window) {
    Buffer b(0x90001);
    const auto n=std::fread(b.data(),1,b.size(),stdin);
    if (std::ferror(stdin) || n==b.size()) return 77;
    b.resize(n);
    return saved::report({b.data(),b.size()},window,false);
}
#endif
#ifdef ORCHARD_BOARD_OWNER
static void secondInterface() {
    for (unsigned gap:{0u,512u,4096u}) {
        const unsigned logical=gap ? primary : 0;
        const unsigned mem=logical+gap+app+48+512;
        auto good=romFixture(0,gap,true,true,0);
        good[mem+7]=2;
        dword(good,mem+8,3);
        dword(good,mem+12,92);
        dword(good,mem+16,1);
        dword(good,mem+20,32);
        dword(good,mem+44,logical+512);
        dword(good,mem+52,640);
        checksum(good,0,primary);
        Layout layout{};
        const char *reason="unset";
        auto check=[&](const Buffer &b) { return inspectBoard({b.data(),b.size()},layout,reason); };
        assert(check(good)==Result::layoutOnly && !reason && layout.devinit.boot.bytes);
        auto reject=[&](unsigned field,uint32_t value) {
            auto bad=good;
            dword(bad,mem+field,value);
            checksum(bad,0,primary);
            assert(check(bad)==Result::application && reason && !std::strcmp(reason,"interface"));
            assert(!layout.devinit.boot.bytes && !layout.version);
        };
        for (unsigned pos:{4u,20u,32u,84u,93u,128u,UINT32_MAX}) reject(12,pos);
        reject(8,1); reject(8,9); reject(16,3); reject(20,12);
        reject(44,logical+516); reject(52,644);
        good[version]^=1;
        assert(check(good)==Result::checksum && !std::strcmp(reason,"image-checksum"));
    }
    std::puts("GP106: second DEVINIT slot, three EFI layouts, 42 invalid records rejected.");
}
#endif

#ifdef ORCHARD_COLD_COPY
static int checkColdCopy() {
    IOMapper system;
    IOMapper::gSystem=&system;
#ifdef ORCHARD_COLD_BANK
    checkColdCatalog();
#endif
    checkColdAliases();
    checkColdCancellation();
    coldDispatchTests();
    assert(!system.refs);
    IOMapper::gSystem=nullptr;
    return 0;
}
#endif

int main(int argc, char **argv) {
#ifdef ORCHARD_GP106_NESTED
#ifdef ORCHARD_NESTED_COPY
    if (argc==2 && !std::strcmp(argv[1],"--nested-copy")) return checkColdCopy();
#endif
    if (argc==2 && !std::strcmp(argv[1],"--nested-fixture")) {
        const auto b=syntheticNested();
        return std::fwrite(b.data(),1,b.size(),stdout)==b.size() ? 0 : 1;
    }
    if (argc!=2 || std::strcmp(argv[1],"--nested")) return 77;
    checkNestedDriver();
#ifdef ORCHARD_NESTED_POLL
    checkPowerPoll();
#ifdef ORCHARD_NESTED_DECODE
    checkPowerDecode();
#endif
#elif defined(ORCHARD_NESTED_PORT)
    checkPowerPort();
#endif
    return 0;
#endif
#if defined(ORCHARD_COLD_SURFACE) && defined(ORCHARD_COLD_COPY) && !defined(ORCHARD_NESTED_COPY)
    // Generated input for end-to-end testing of the isolated capture reader.
    if (argc==2 && !std::strcmp(argv[1],"--surface-fixture")) {
        const auto b=coldFirmware();
        return std::fwrite(b.data(),1,b.size(),stdout)==b.size() ? 0 : 1;
    }
#endif
#ifdef ORCHARD_SAVED_SHADOW
    if (argc==2 && !std::strcmp(argv[1],"--saved-shadow")) return savedShadow(false);
    if (argc==2 && !std::strcmp(argv[1],"--saved-window")) return savedShadow(true);
    if (argc!=1) return 77;
    checkShadow();
    checkNested();
#endif
#ifdef ORCHARD_NVDRIVER_REFERENCE
    if (argc!=1) return 77;
    comparePacks();
#endif
#ifdef ORCHARD_BANK_REPLAY
    checkDirectory();
#endif
#ifdef ORCHARD_DMEM_WORDS
#ifdef ORCHARD_COLD_BANK
    if (argc!=2 || std::strcmp(argv[1],"--cold-copy")) dataWords();
#else
    dataWords();
#endif
#endif
#ifdef ORCHARD_BOARD_OWNER
    secondInterface();
#endif
#ifdef ORCHARD_TEST_EFI_CACHE
    if (argc==2 && (!std::strcmp(argv[1],"--efi-fixture") || !std::strcmp(argv[1],"--efi-short"))) {
        // Same generated body. Only the public PCIR length and legacy
        // checksum differ; NPDE still identifies the short primary.
        auto b=cacheRecord();
        b.resize(0x80000,0xff);
        if (!std::strcmp(argv[1],"--efi-fixture")) word(b,pcir+16,unsigned(b.size()/512));
        checksum(b,0,primary);
        assert(surfaceCacheRecord({b.data(),b.size()}));
        return std::fwrite(b.data(),1,b.size(),stdout)==b.size() ? 0 : 1;
    }
    if (argc==2 && !std::strcmp(argv[1],"--efi-cache")) {
#ifdef ORCHARD_EFI_PACKING
        testCachePacking();
#endif
        const auto data=romFixture(0,512,true,true,1);
        const auto observed=cacheRecord();
        testCache(data.data(),data.size(),observed.data(),observed.size());
        return 0;
    }
#endif
#ifdef ORCHARD_COLD_COPY
    if (argc==2 && !std::strcmp(argv[1],"--cold-copy")) return checkColdCopy();
#endif
#if defined(ORCHARD_PMU_HOST) || defined(ORCHARD_PMU_POLL)
    if (argc==2 && !std::strcmp(argv[1],"--interrupt-only")) {
#ifdef ORCHARD_PMU_HOST
        checkPowerHost();
#else
        checkPowerPoll();
#ifdef ORCHARD_PMU_DECODE
        checkPowerDecode();
#endif
#endif
        return 0;
    }
#endif
    if (argc == 2 && !std::strcmp(argv[1], "--saved")) return savedImage(false);
    if (argc == 2 && !std::strcmp(argv[1], "--saved-board")) return savedImage(true);
    if (argc != 1) return 1;
#ifdef ORCHARD_REPLAY
    replayChecks();
#endif
#ifdef ORCHARD_BOARD_WINDOW
    checkBoard();
#endif
    unsigned accepted = 0;
    for (unsigned prefix : {0u, 512u, 1024u})
        for (unsigned gap : {0u, 512u, 1536u})
            for (bool extended : {false, true})
                for (bool both : {false, true})
                    for (unsigned n = 0; n < 16; ++n) {
                        compare(romFixture(prefix, gap, extended, both, n), prefix, gap, both, n);
                        ++accepted;
                    }
    invalid();
    limits();
    checkPmu();
#ifdef ORCHARD_PMU_SEQUENCE
    sequenceInterruptions();
#endif
#ifdef ORCHARD_PMU_POLL
    checkPowerPoll();
#ifdef ORCHARD_PMU_DECODE
    checkPowerDecode();
#endif
#elif defined(ORCHARD_PMU_PORT)
    checkPowerPort();
#endif
#ifdef ORCHARD_PMU_HOST
    checkPowerHost();
#endif
    interrupted();
    std::printf("GP106 ROM metadata: %u synthetic layouts, %u refusals. No hardware.\n",
                accepted, rejected);
    std::printf("GP106 DEVINIT: %u synthetic steps. No device, PCI access or firmware execution.\n",
                comparedSteps);
#ifdef ORCHARD_VBIOS_REFERENCE
    std::puts("All 34 metadata fields agree with Linux v6.12 on each accepted fixture.");
#endif
#ifdef ORCHARD_VBIOS_NVGPU
    std::puts("All 20 fields and complete transfer traces agree with nvgpu on each accepted fixture.");
#endif
#ifdef ORCHARD_PMU_REFERENCE
    std::puts("PPWR writes and service order agree with nvgpu on each accepted fixture.");
#endif
}
