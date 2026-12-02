/*
 * Orchard Camera: interface shared by OrchardCamera.kext and its root-only
 * user-space clients (orchard-cam, orchard-camerad).
 *
 * The kext is deliberately thin. It owns the Intel IPU3 CIO2 (CSI-2 receiver,
 * PCI 8086:9d32) of the Surface Book 2, and gives one root client at a time:
 *   - CIO2 BAR0 and camera GPIO mappings; I2C controller slots are reserved
 *     and never mapped. Front-camera CCI goes through its VoodooSerial nub.
 *   - CIO2 PCI configuration access (BARs and ROM excluded);
 *   - page-aligned DMA buffers below 2^39 with their device addresses;
 *   - a teardown list that the kext replays if the client exits or crashes.
 * All camera logic (sensor power-up, sensor init, CSI-2 and DMA programming,
 * image processing) lives in user space, so it can change without a reboot.
 *
 * On client exit the kext always halts every CIO2 DMA channel and clears bus
 * mastering before releasing any DMA buffer. A buffer is leaked rather than
 * freed if the hardware does not confirm the halt.
 */
#ifndef ORCHARD_CAMERA_SHARED_H
#define ORCHARD_CAMERA_SHARED_H

#include <stdint.h>

#define kOrchardCameraClassName      "OrchardCamera"
#define kOrchardCameraInterfaceVersion 2u

enum OrchardCameraRegion {
    kOCRegionCIO2     = 0, /* IPU3 CIO2 BAR0, 64 KiB                      */
    kOCRegionI2C2     = 1, /* LPSS I2C2 (front OV5693 at 0x36), 4 KiB     */
    kOCRegionI2C3     = 2, /* LPSS I2C3 (rear OV8865, IR OV7251), 4 KiB   */
    kOCRegionGPIOCom0 = 3, /* Sunrise Point-LP GPIO community 0 (A, B)    */
    kOCRegionGPIOCom1 = 4, /* GPIO community 1 (C, D, E)                  */
    kOCRegionGPIOCom3 = 5, /* GPIO community 3 (F, G)                     */
    kOCRegionCount    = 6
};

enum OrchardCameraMethod {
    kOCMethodGetInfo        = 0,  /* -> version, max DMA buffers, mapper present */
    kOCMethodRegionInfo     = 1,  /* region -> phys address, length, present     */
    kOCMethodRead32         = 2,  /* region, offset -> value                      */
    kOCMethodWrite32        = 3,  /* region, offset, value                        */
    kOCMethodConfigRead     = 4,  /* offset, width(1,2,4) -> value                */
    kOCMethodConfigWrite    = 5,  /* offset, width(1,2,4), value                  */
    kOCMethodSetBusMaster   = 6,  /* enable                                       */
    kOCMethodSetMemEnable   = 7,  /* enable                                       */
    kOCMethodAllocDMA       = 8,  /* bytes -> id, segment count                   */
    kOCMethodGetDMASegment  = 9,  /* id, index -> device address, length          */
    kOCMethodFreeDMA        = 10, /* id (refused while any CIO2 DMA is enabled)   */
    kOCMethodSetTeardown    = 11, /* struct OCTeardownEntry[] (replaces list)     */
    kOCMethodStopCIO2       = 12, /* run the built-in halt -> 1 if all halted     */
    kOCMethodFrontCCI       = 13, /* op, 16-bit sensor register, width, value -> result */
    kOCMethodCount          = 14
};

/* Memory types for IOConnectMapMemory64: regions 0..5, DMA buffers 0x100+id. */
#define kOCDMAMemoryTypeBase 0x100u
#define kOCMaxDMABuffers     64u
#define kOCMaxDMABytes       (64u * 1024u * 1024u)

/*
 * Teardown entry: read-modify-write of one 32-bit register,
 * new = (old & ~mask) | (value & mask), then wait delayUs microseconds.
 * Replayed in order after the CIO2 halt when the client goes away.
 */
typedef struct OCTeardownEntry {
    uint32_t region;
    uint32_t offset;
    uint32_t mask;
    uint32_t value;
    uint32_t delayUs;
} OCTeardownEntry;

#define kOCMaxTeardown 32u

/* CIO2 registers the kext itself needs for the emergency halt. */
#define OC_CIO2_PIPE_BASE(n)        ((n) * 0x400u)
#define OC_CIO2_CSIRX_ENABLE        0x000u
#define OC_CIO2_MIPIBE_ENABLE       0x100u
#define OC_CIO2_IRQCTRL_MASK        0x304u
#define OC_CIO2_IRQCTRL_ENABLE      0x310u
#define OC_CIO2_INT_EN              0x1420u
#define OC_CIO2_CDMAC0(n)           (0x1508u + 0x10u * (n))
#define OC_CIO2_CDMAC0_DMA_EN       (1u << 30)
#define OC_CIO2_CDMAC0_DMA_HALTED   (1u << 31)
#define OC_CIO2_PXM_FRF_CFG(n)      (0x1720u + 0x30u * (n))
#define OC_CIO2_PXM_FRF_CFG_ABORT   (1u << 2)
#define OC_CIO2_PBM_FOPN_ABORT      0x1474u
#define OC_CIO2_NUM_DMA_CHAN        20u
#define OC_CIO2_NUM_PORTS           4u

#endif
