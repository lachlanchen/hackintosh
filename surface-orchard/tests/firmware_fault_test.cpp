#include "MarvellW8897FirmwareProtocol.hpp"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <vector>

using namespace MarvellW8897FirmwareProtocol;

#define CHECK(value) do { if (!(value)) throw std::runtime_error(#value); } while (0)

#ifdef ORCHARD_SCRATCH_TEST
static bool failAllocation;
static void *held;
static unsigned allocations;
void *IOMalloc(size_t size) {
    CHECK(!held && size==kDmaBufferSize);
    if (failAllocation) return nullptr;
    ++allocations;
    held=std::malloc(size);
    return held;
}
void IOFree(void *p,size_t size) {
    CHECK(held && p==held && size==kDmaBufferSize);
    for (size_t i=0;i<size;++i) CHECK(static_cast<uint8_t *>(p)[i]==0);
    std::free(held);
    held=nullptr;
}
#endif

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
#ifdef ORCHARD_SCRATCH_TEST
        CHECK(data==held);
#endif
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
#ifdef ORCHARD_SCRATCH_TEST
    allocations=0;
#endif
    const Result result = upload(device, image.data(), image.size());
#ifdef ORCHARD_SCRATCH_TEST
    CHECK(!held && allocations<=1);
    if (!device.blocks.empty()) CHECK(allocations==1);
#endif
    CHECK(!device.inFlight);
    CHECK(device.finishes == device.blocks.size());
    CHECK(device.delay <= 31000000);
    return result;
}

void checkStatuses() {
#ifdef ORCHARD_SCRATCH_TEST
    ScriptedDevice unavailable;
    failAllocation=true;
    CHECK(run(unavailable).status==Status::DmaTransferFailed);
    CHECK(!unavailable.writes && unavailable.blocks.empty() && !allocations);
    failAllocation=false;
#endif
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

void checkPaddedRetries() {
    std::vector<uint8_t> image(kMaxHelperRequest+1);
    for (size_t i=0;i<image.size();++i) image[i]=static_cast<uint8_t>(i*97+7);
    for (uint32_t n=2;n<=kMaxHelperRequest;n+=2) {
        ScriptedDevice device;
        device.requests={n,n-1,n-1,kMaxHelperRequest};
#ifdef ORCHARD_SCRATCH_TEST
        allocations=0;
#endif
        const auto result=upload(device,image.data(),image.size());
        CHECK(result.status==Status::Complete && result.retryCount==2);
        CHECK(!device.inFlight && device.finishes==4 && device.blocks.size()==4);
        CHECK(device.blocks[0]==device.blocks[1] && device.blocks[1]==device.blocks[2]);
        const auto checkBlock=[&](size_t index,size_t begin,size_t count) {
            const auto &bytes=device.blocks[index];
            CHECK(bytes.size()==(count+255)/256*256);
            for (size_t i=0;i<bytes.size();++i)
                CHECK(bytes[i]==(i<count ? image[begin+i] : 0));
        };
        checkBlock(0,0,n);
        checkBlock(3,n,image.size()-n);
#ifdef ORCHARD_SCRATCH_TEST
        CHECK(!held && allocations==1);
#endif
    }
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
        checkPaddedRetries();
        checkEveryRegisterFailure();
        std::puts("firmware fault-injection tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
