#pragma once
#include <stddef.h>
#include <stdint.h>

namespace orchard {
namespace gr {
// A bundle token and a class method are not BAR offsets. Keep the destination
// with each decoded value, including when the numeric addresses happen to match.
enum class Kind { noncontext, context, bundle, method };
struct Entry {
    Kind kind;
    uint32_t address, value, index, objectClass;
};

inline size_t stride(Kind kind) {
    switch (kind) {
        case Kind::context: return 12;
        case Kind::noncontext: case Kind::bundle: case Kind::method: return 8;
    }
    return 0;
}

inline uint32_t word(const uint8_t *p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 |
           uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

// Decode only. Callers must independently identify/checksum the whole firmware;
// a structurally valid record does not authorize any hardware write.
inline bool decode(Kind kind, const uint8_t *data, size_t bytes, size_t n, Entry &out) {
    const size_t width = stride(kind);
    if (!data || !width || bytes % width || n >= bytes / width) return false;
    const uint8_t *p = data + n * width;
    const uint32_t key = word(p);
    Entry next{kind, key, word(p + width - 4), 0, 0};
    if (kind == Kind::method) {
        next.objectClass = key & 0xffff;
        next.address = (key >> 16) * 4;
        if (!next.objectClass) return false;
    } else if (kind != Kind::bundle) {
        if (key & 3) return false;
        if (kind == Kind::context) next.index = word(p + 4);
    }
    out = next;
    return true;
}
}
}
