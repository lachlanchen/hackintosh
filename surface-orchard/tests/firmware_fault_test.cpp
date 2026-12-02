#include "MarvellW8897FirmwareProtocol.hpp"
#include <cstdio>
#include <stdexcept>
#include <vector>

using namespace MarvellW8897FirmwareProtocol;

#define CHECK(value) do { if (!(value)) throw std::runtime_error(#value); } while (0)

class ScriptedDevice final : public Device {
public:
    std::vector<uint32_t> requests {1024, 1024};
    std::vector<std::vector<uint8_t>> blocks;
    size_t reads = 0, writes = 0, failRead = 0, failWrite = 0;
    size_t finishes = 0, aborted = 0;
    uint32_t initialStatus = 0;
    bool readyTimeout = false, doorbellTimeout = false, transferFailure = false;
    bool inFlight = false, ready = false;
    size_t requestIndex = 0;
    uint64_t delay = 0;

    bool read32(uint32_t offset, uint32_t& value) override {
        if (++reads == failRead) return false;
        switch (offset) {
            case 0x0c44: value = ready ? 0xfedcba00U : initialStatus; return true;
            case 0x0c40:
                value = requestIndex < requests.size() ? requests[requestIndex++] : 0;
                return true;
            case 0x0c1c: value = doorbellTimeout ? 2 : 0; return true;
            default: throw std::runtime_error("unexpected register read");
        }
    }
    bool write32(uint32_t offset, uint32_t value) override {
        if (++writes == failWrite) return false;
        switch (offset) {
            case 0x0c34: CHECK(value == 0); return true;
            case 0x0c3c: CHECK(value == 15); return true;
            case 0x0cf0:
                CHECK(value == 0xfedcba00U);
                ready = !readyTimeout;
                return true;
            default: throw std::runtime_error("unexpected register write");
        }
    }
    bool transmit(const uint8_t* data, uint32_t size) override {
        CHECK(!inFlight);
        CHECK(size > 0 && size <= kDmaBufferSize && size % kDownloadBlockSize == 0);
        if (transferFailure) return false;
        inFlight = true;
        blocks.emplace_back(data, data + size);
        return true;
    }
    void finish(bool acknowledged) override {
        CHECK(inFlight);
        inFlight = false;
        ++finishes;
        if (!acknowledged) ++aborted;
    }
    void delayMicroseconds(uint32_t usec) override { delay += usec; }
};

Result run(ScriptedDevice& device) {
    std::vector<uint8_t> image(2048);
    for (size_t i = 0; i < image.size(); ++i) image[i] = static_cast<uint8_t>(i);
    const Result result = upload(device, image.data(), image.size());
    CHECK(!device.inFlight);
    CHECK(device.finishes == device.blocks.size());
    CHECK(device.delay <= 31000000);
    return result;
}

void checkStatuses() {
    ScriptedDevice firstRetry;
    firstRetry.requests = {1025};
    CHECK(run(firstRetry).status == Status::RetryWithoutBlock);
    CHECK(firstRetry.blocks.empty());

    ScriptedDevice oversized;
    oversized.requests = {4096};
    CHECK(run(oversized).status == Status::InvalidHelperRequest);
    CHECK(oversized.blocks.empty());

    ScriptedDevice oversizedRetry;
    oversizedRetry.requests = {1024, 4097};
    CHECK(run(oversizedRetry).status == Status::InvalidHelperRequest);
    CHECK(oversizedRetry.blocks.size() == 1);

    ScriptedDevice retries;
    retries.requests = {1024, 1025, 1025, 1025};
    const auto result = run(retries);
    CHECK(result.status == Status::TooManyRetries);
    CHECK(result.bytesTransferred == 1024 && result.retryCount == 2);
    CHECK(retries.blocks.size() == 3);
    CHECK(retries.blocks[0] == retries.blocks[1] && retries.blocks[1] == retries.blocks[2]);

    ScriptedDevice failedTransfer;
    failedTransfer.transferFailure = true;
    CHECK(run(failedTransfer).status == Status::DmaTransferFailed);
    CHECK(failedTransfer.blocks.empty());

    ScriptedDevice stalledDoorbell;
    stalledDoorbell.doorbellTimeout = true;
    CHECK(run(stalledDoorbell).status == Status::DoorbellTimeout);
    CHECK(stalledDoorbell.aborted == 1);

    ScriptedDevice noHelper;
    noHelper.requests.clear();
    CHECK(run(noHelper).status == Status::HelperTimeout);
    CHECK(noHelper.blocks.empty());

    ScriptedDevice stalledFirmware;
    stalledFirmware.readyTimeout = true;
    CHECK(run(stalledFirmware).status == Status::FirmwareReadyTimeout);

    ScriptedDevice removed;
    removed.initialStatus = 0xffffffffU;
    CHECK(run(removed).status == Status::RegisterAccessFailed);
    CHECK(removed.writes == 0);

    ScriptedDevice otherOwner;
    otherOwner.initialStatus = 1;
    CHECK(run(otherOwner).status == Status::NotDownloadOwner);
    CHECK(otherOwner.writes == 0);

    ScriptedDevice alreadyReady;
    alreadyReady.initialStatus = 0xfedcba00U;
    CHECK(run(alreadyReady).status == Status::AlreadyReady);
    CHECK(alreadyReady.writes == 0);
}

void checkEveryRegisterFailure() {
    ScriptedDevice baseline;
    CHECK(run(baseline).status == Status::Complete);
    for (size_t n = 1; n <= baseline.reads; ++n) {
        ScriptedDevice device;
        device.failRead = n;
        CHECK(run(device).status == Status::RegisterAccessFailed);
    }
    for (size_t n = 1; n <= baseline.writes; ++n) {
        ScriptedDevice device;
        device.failWrite = n;
        CHECK(run(device).status == Status::RegisterAccessFailed);
    }
    std::printf("Injected failures at %zu reads and %zu writes\n", baseline.reads, baseline.writes);
}

int main() {
    try {
        checkStatuses();
        checkEveryRegisterFailure();
        std::puts("firmware fault-injection tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
