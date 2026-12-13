#include <IOKit/IOService.h>
#include <libkern/c++/OSData.h>
#include "ApertureCard.hpp"

class OrchardGP106Aperture : public IOService {
    OSDeclareDefaultStructors(OrchardGP106Aperture)
public:
    bool start(IOService *provider) override;
};
OSDefineMetaClassAndStructors(OrchardGP106Aperture, IOService)

bool OrchardGP106Aperture::start(IOService *provider) {
    auto pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci) return false;
    const UInt8 yes = 1;
    auto marker = OSDynamicCast(OSData, pci->getProperty("orchard,gp106-aperture-trial"));
    if (!marker || !marker->isEqualTo(&yes, 1) || !IOService::start(provider)) return false;
    orchard::Evidence result;
    const char *state;
    {
        Card device{pci,this};
        state = orchard::identify(device, result);
    }
    setProperty("OrchardApertureState", state);
    if (result.initial.card) setProperty("OrchardPCICommand", result.initial.command, 16);
    if (result.initial.power >= 0) setProperty("OrchardPCIDState", static_cast<unsigned>(result.initial.power), 8);
    if (result.read) setProperty("OrchardBoot0", result.boot0, 32);
    setProperty("OrchardDecodeEnableIssued", result.changed);
    setProperty("OrchardDecodeRestored", result.restored);
    registerService();
    return true;
}
