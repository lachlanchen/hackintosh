#include "MarvellW8897FirmwareInput.hpp"
#include <cassert>
#include <vector>

struct Descriptor {
    std::vector<uint8_t> data;
    int started = 0, finished = 0, prepareError = 0, completeError = 0;
    size_t shortAt = size_t(-1);
    size_t getLength() const { return data.size(); }
    int prepare() { ++started; return prepareError; }
    int complete() { ++finished; return completeError; }
    size_t readBytes(size_t pos, void* out, size_t count) {
        assert(started == 1 && finished == 0 && count <= data.size()-pos);
        memcpy(out, data.data()+pos, count);
        return count - (pos == shortAt);
    }
};
int main() {
    const std::vector<uint8_t> image(723540, 0x57);
    auto check = [&](Descriptor d, bool ok, int starts, int finishes) {
        assert(MarvellW8897FirmwareInput::matches(d, image.data(), image.size()) == ok);
        assert(d.started == starts && d.finished == finishes);
    };
    Descriptor d{image};
    check(d, true, 1, 1);
    for (size_t pos : {size_t(0), size_t(512), image.size()-1}) {
        d.data[pos] ^= 1; check(d, false, 1, 1); d.data[pos] ^= 1;
    }
    d.shortAt = (image.size()-1) / 512 * 512; check(d, false, 1, 1);
    d.shortAt = size_t(-1); d.completeError = 1; check(d, false, 1, 1);
    d.prepareError = 1; check(d, false, 1, 0);
    d.data.pop_back(); check(d, false, 0, 0);
}
