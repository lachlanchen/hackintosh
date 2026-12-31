"""Verify the offline Surface GP106 kexts without a boot profile or hardware I/O."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import plistlib

from boot_imports import check, nm, reference_report, resolve
from usb_gpu_visibility import inventory
from verify_recovery import digest

# Plist, Mach-O, then exact BootKC provider counts (iokit, libkern, mach, bsd).
BUILDS = {
    "OrchardGP106Qualification": (
        "044579c438899b0784ad67637c0c72fe5755fe41d69bae8d60b4a52c7b90856d",
        "be226c58a2e1c55c8c4248f92514a8d19a84deb9ac1d7f070cb4ca4923e54481", (246, 69, 2, 1)),
    "OrchardGP106Identity": (
        "cdf5377e3d05c5744cf6ea02f05812f92cf67d3b6e297b8c19fb5e2e5cdf0d9f",
        "9a7ed3a4e5ccfbb89ec59298521cb72fc1d28a70cb497a7e201b523c8f570e7a", (237, 56, 1, 0)),
    "OrchardGP106Aperture": (
        "321bfbcfc02df605498996bd4303218ec06acbe08c38619729f7a131e0b4d526",
        "74ba685cfd1b3a7a85c3f37b5963d9db1c5609bdec2aa12a9a478e5cd067ac35", (238, 56, 1, 0)),
    "OrchardGP106MemoryTrial": (
        "4928000ebd87e8ff1d9c4ae4778b6b238c4150523fde0ed51263fd242884a58e",
        "a38d977114b4d1f66259b410e966c1ec3244080b4266fc2925df407be6947ef3", (246, 70, 2, 1)),
}


CAPACITY = (BUILDS["OrchardGP106Qualification"][0],
            "f07be593ea5fa0558718750a5c7d3ee395bb4f9721e2f4395624a0a8d4e51c89", (245, 69, 2, 1))
INVENTORY = (CAPACITY[0], "db15090691bcb16b284bcdf1ed7cc6b7e2977470ae8d0b211345f0ae045b55c6", CAPACITY[2])
BOARD = ("fdb5c0f0666ed0c99f37770dd5b89df4b16ca0a7118aacbfeb0b6fbf21c4e217",
         "d1129a2cf731156cba5cc713c7a914e01af43ee320ddd5e200e3cd6c44cad222", (245, 70, 4, 1))
PATHS = ("b425b66f8e529df8da7f372ac3fad4a5cfbdd91dd11fe9701a759715eecf8642",
         "5e7aa796017e30d1ef26bc55a2971dfb7ee7674d3148712f2de476ff81eab23d", BOARD[2])
DRAIN = ("f312f54105fdc8d2ede6b8f9a735b6ab29461a5a762da111515944bf668ea2d6",
         "e20af90ee8ad6587842882e1d624f2598caae8a609847ec4bd0a21d7827a2143", (246,70,4,1))
LEASE = ("1cc2e557390f6c7c25940f7b5ebc2ffbc9ed335c116442036e3cd778219bfe8b",
         "f3a75cbe4caa9888ccee7fba5e48e11f9efd0fe5800f820fa50993e535a8a2bc", DRAIN[2])
HOST_SURVEY = ("3c3bd4bb4b31ab0fc2ef09a02a4e82164f73d81cf0cf819fa99538e6570e1782",
               "e39cfd7c2abadd8423022ed251a578610723551aa7d6d9dbd9ea9d6be6cb47cb", (246,71,4,1))
SIZING = ("e72ad399c6cd497e65ff036698fc10759ac6bb91accb11d55291c2a3be7e14c8",
          "f2d25219893ea384f73426b38ecf72ac495dfe19168f17910f78b89ea2c1588b", HOST_SURVEY[2])
PMU = ("3b630f0da73d0aed5d457b29a08e2eac2c0140eb4bc66890deac0e30c5bdc3f2",
       "75a025445c9200119b81662d7692b2e9b16fa787bf883eb3e727cfd4d99d6727", HOST_SURVEY[2])
AUDIT = ("9d0fad7e9dc35288c09cdf2705245014fb778ad48bd90d0aeedd79dae71f2b99",
         "5033c1f7cc0a3c5ac546e0ac501fac2a5452329d5688bfb135ceaeeb08b4c18a", PMU[2])
PACE = (AUDIT[0], "990396ba5ae4d4851de1c9a7a0903daf687ff1e179b5f81460b2d512b924a189", AUDIT[2])
OWNER = (AUDIT[0], "abc0bf0c5fdec8814b56f4c04068026e8ed74f9b479792c85ba13860507a66bd", AUDIT[2])
MIRROR = (AUDIT[0], "5c20eccc017a6584831252500d78f68785423199343aeba8f39422dcdfba09f0", AUDIT[2])
SPAN = (AUDIT[0], "631af1668118d31a2d8ce5836e7563e6a8d04aa7911c10b61b8d07a1fee10a48", AUDIT[2])
PROOF = (AUDIT[0], "ca73a04ca56d05f7f9527dae664fccd46546e1dad41504f4414a67bbfdbe0efa", AUDIT[2])
STEP = (AUDIT[0], "f6298066f10c25694ef89e419e9e1cad52453cd6d4640eeddc5840a4f3ec835b", AUDIT[2])
BRIDGE = (AUDIT[0], "a1236140a03b245a5e4ab28c1ae9b0c283a9787f7556962c25e907be68f0f499", AUDIT[2])
DOCK = (AUDIT[0], "949e284066d8c4785d1ed52ba36dff5fdbbe77f2bdc14f460511b32741e5d403", AUDIT[2])
ONE = (AUDIT[0], "09b7eed2f8fd3a40534ed0d713108b9c801cfbef2202ce136ae48cd25efb22ec", (246,74,4,1))
CAPTURE = (AUDIT[0], "958204ba37503ed5c1a6696ab2f57a8139a480161fdcfa45d5cfe5da7a4535fa", (244,74,4,2))
POWER_STATE = (AUDIT[0], "f9cbd087be09aa5f1967a8fc67d1d6f564349159ac02d0f0cc5bd20004f55fc5", (246,70,4,1))
POWER_FENCED = (POWER_STATE[0], "52939302da13b6169f3f5c3fea820045cec3630590d12611ae3fc440bb5004c6", POWER_STATE[2])
POWER_SETTLE = (POWER_STATE[0], "16e9d358d48af6348a9a95ca06653967730ee9f6291516e37619175e598f995f", (247,70,4,1))
POWER_LIMITS = (POWER_SETTLE[0], "6a09cbddb56544afa234d90d410612862fe2559b4210ee145b4dad5fa50d3a47", POWER_SETTLE[2])
POWER_LINES = (POWER_LIMITS[0], "4ba8e6bdee3632672151777ed57da1b767b56a6cac1e7b20926a6bb53d569521", POWER_LIMITS[2])
POWER_VISIT_OBJECT = "2a880b2367329428fb5a0657f3b9528cbd67f6acb6fe925a7e669e2218e18f08"
POWER_VISIT_NAMES = "52af5cfb50f05e7e2a90e8f2f095d119c0659ea6b61d026b5a885b1abf28187b"
POWER_VISIT_PROVIDERS = "4ac0410e2894f91b3b4ccd245d52b34e34ce5df51eb0e7ce4a0d8c174072ddb2"
AUDIT_IMPORTS = "1e3f0ff58c979a7c6d047edca1761d98ae128dd07bd353844313fc2e67af5696"
WORD_OBJECT = "cc3b8b4a4d07c1d836592f5248756984d996428d57545187ad975467afd506f8"
WORD_WRITE = "__ZN11IOPCIDevice21extendedConfigWrite16Eyt"


COPY_OBJECT = "63a5ce75411f74d32deb3a02fced88fda2fdbb49bfd52a5d4b70374e310f2ed1"
COPY_PROVIDERS = {"com.apple.kpi.iokit": 12, "com.apple.kpi.libkern": 8,
                  "com.apple.kpi.mach": 3, "com.apple.iokit.IOPCIFamily": 4}
ACR_OBJECT = "fedf337d2b9744fcabb8c11152954ec1be7e364d5e761da9af5217f81ee7c4c7"
ACR_PROVIDERS = {"com.apple.kpi.iokit": 9, "com.apple.kpi.libkern": 8,
                 "com.apple.kpi.mach": 1, "com.apple.iokit.IOPCIFamily": 3}
FALCON_OBJECT = "144e6a7ce5bdcd59fc361556ca7ceb2b395f737bbb0e366ddc3bce5217e366ba"
WINDOW_OBJECT = "e288ccb871075cd14ebfe8ff9d8d2ad3d0e415f65525672bc02ca86a322984c7"
GRAPHICS_OBJECT = "e842304e92108139f32b3a713f06e4705b9b4e9931453f7d5780da8b67d99526"
BOUND_OBJECT = "726b1e9509befdd43669412dcc3b69003a52a79bc8b4d5ca39a70b6b3c700944"
QUEUE_OBJECT = "282b69e56027b273043d1a83f76ffa52b92d80d67ef775e088a2a41bf4a6b040"
TRAINING_OBJECT = "bd1997587efa71fd47bfc7eb732c6856b5382ae0cb5633ccee4ac4ab572e6db7"
UPLOAD_OBJECT = "445907c0fb8ea53ffb8732c9a32fc41fc20021a7ce1dfd1343e051d2731ef79f"
SYNC_OBJECT = "83b58ade509878a77b6cb03274e880ae7d56c3e8e2ce28f60772676afa8f166f"
PORTS_OBJECT = "a29f7e6e468794dbd8ab95680e5fd659a322276fa0b04281ec2e7b86b995f4e6"
RESIDENT_OBJECT = "16bd8383940e38b2fdbc0902fbfd04e499e55375f413426ce16dc3c42dad4f1a"
DEVICE_OBJECT = "b7264c23e99b43734078cded1187043d96493ede5d3ac651ca0a9d9f5c187f20"
CARD_OBJECT = "ec60aa4addec26e748a9ea86db9866966605cf055e395cfaf71b1d05b4cfd9b6"
INSTANCE_OBJECT = "beea9e3c1779a6dae4666858a3d45c77fb66e5eb1464fc34d2961997928201bf"
RECORD_OBJECT = "9d5c53dd799e4dad5a975c2eda3d3eb68c9f46a44c5ee53b2393acee7ea1f393"
PMU_PORT_OBJECT = "983a7b6a53b3c8c641cd2a2bd6ed40b0229060005919bc052af8e2166c4a81d4"
PMU_HOST_OBJECT = "93ffade06d90daea24f34a86904f0780a2806fe92a0a9a4531cb67d4fc8eed2f"
PMU_POLL_OBJECT = "ca43cc9d123a2cbd9f9155afb1cff4e30edac334a3df16a655fe6d33f8cce9a5"
PMU_DECODE_OBJECT = "cb458c5547a8aefb08e8320b521953eb599385594f575c2bfc19f0fce9b85d4e"
PMU_POST_OBJECT = "004d0bcc319a306a10bd48b896621c0d82e530ccda8064bba5214837451651e5"
PMU_ROUTES_OBJECT = "dfdba626c38e2ef916c9e33df64b6d2eaf89c14ac02cf1bc3307f654880e8f3d"
COLD_COPY_OBJECT = "e6a2b67187065163cb6b566537bc4cf3cbf34b5b4f0231e9b4df52275f20ad46"
COLD_JOB_OBJECT = "8fd6dbdb1181a9693f78e017d9b6db70ecbac779318dcd3a5d86f80ea70ddcc0"
COLD_DATA_OBJECT = "6dff9d53caf8993a5bdbcf8b573c75cd125a8a6b8a9983b3a0fc29a56b4496d7"
COLD_BANK_OBJECT = "7e6e7c6c43c86dd28420310bdbf17f97657e50fc205d868fc6042b849d0cc9fc"
COLD_OPEN_OBJECT = "e960b327ac085bde1a1084d98d6afbeef96c0a726047a8d4514fb88e383cdbb7"
COLD_WATCH_OBJECT = "340685c928ba3224c1932fabfc604318e8e624d30b3da2cfc5afd086c2c06294"
COLD_SERVICE_OBJECT = "dd81d2d261bccca7643e24c5458c39412fd47d2e46f5ea75c675dc613861a890"
COLD_SURFACE_OBJECT = "5ab587d7aa734f0523e01928d539c9549765f25a275c24c896a520dc0de96878"
NESTED_OBJECT = "054e8f11f4ef32936a90e3990aef5aac22bd8254799b59a954bfe455961b8a88"
NESTED_PMU_OBJECT = "72ba19352d94215e9101e612dfd6b4d02d8c7ba7ebb3dad62fc0db629c86bc78"
NESTED_PORT_OBJECT = "f1414a789b076d5c376484395031ae46dc26a7081bfdf4eb69210e01b1a7268a"
NESTED_POLL_OBJECT = "4d048979dfce66e0e4d5bbfa9ae28a849ddb85d8de08976bddeffd92cccf3903"
NESTED_DECODE_OBJECT = "0c0376fe744eaecbf0a60a44d02ec5e51f0814f0c630e9a3867a062322059312"
NESTED_POST_OBJECT = "3225588f10c07ba83e0ab7acfd699c7a13009c6f432611335aaa3211e7d8dd33"
NESTED_LOAD_OBJECT = "556450b39f3e2e97683e3efb1e2932b7eb4e100e854debd65de84c7be40d7c28"
NESTED_ROUTES_OBJECT = "b8c3c5f985ef875b6b4acb606acc5eb4a722ca5ab07cec602ac6e283d6c94b7e"
NESTED_COPY_OBJECT = "33f7493004a41b6013b2d77c16b043eaf33269deef346b792c607f2af630e560"
COLD_SERVICE_ADDITIONS = "92e91b03df9b1e8e5c4fc6b32bff2cb3175c89bfb54da8b105a86be210b0a326"
PMU_PORT_IMPORTS = {
    "__ZN11IOPCIDevice19extendedConfigRead8Ey": "com.apple.iokit.IOPCIFamily",
    "__ZN11IOPCIDevice20extendedConfigRead16Ey": "com.apple.iokit.IOPCIFamily",
    "__ZN11IOPCIDevice20extendedConfigRead32Ey": "com.apple.iokit.IOPCIFamily",
    "__ZN15OSMetaClassBase12safeMetaCastEPKS_PK11OSMetaClass": "com.apple.kpi.libkern",
    "__ZN18IOMemoryDescriptor19createMappingInTaskEP4taskyjyy": "com.apple.kpi.iokit",
    "__ZN8IOMapper7gSystemE": "com.apple.kpi.iokit",
    "__ZN8IOMapper9metaClassE": "com.apple.kpi.iokit",
    "__ZNK15OSMetaClassBase8metaCastEPKc": "com.apple.kpi.libkern",
    "__ZNK9IOService10isInactiveEv": "com.apple.kpi.iokit",
    "___bzero": "com.apple.kpi.libkern",
    "_absolutetime_to_nanoseconds": "com.apple.kpi.mach",
    "_clock_get_uptime": "com.apple.kpi.mach",
    "_kernel_task": "com.apple.kpi.mach",
    "_memcpy": "com.apple.kpi.libkern",
}
PMU_HOST_IMPORTS = {
    **PMU_PORT_IMPORTS,
    "_IODelay": "com.apple.kpi.iokit",
    "_IOSimpleLockLock": "com.apple.kpi.iokit",
    "_IOSimpleLockUnlock": "com.apple.kpi.iokit",
}
PMU_DECODE_IMPORTS = {
    **PMU_HOST_IMPORTS,
    WORD_WRITE: "com.apple.iokit.IOPCIFamily",
    "_IOLockLock": "com.apple.kpi.iokit",
    "_IOLockUnlock": "com.apple.kpi.iokit",
}
ENTRY_SYMBOL = "__ZN15IORegistryEntry18getRegistryEntryIDEv"
PMU_POST_IMPORTS = {
    **PMU_DECODE_IMPORTS,
    ENTRY_SYMBOL: "com.apple.kpi.iokit",
    "___stack_chk_fail": "com.apple.kpi.libkern",
    "___stack_chk_guard": "com.apple.kpi.libkern",
}
PMU_ROUTES_IMPORTS = {**PMU_POST_IMPORTS, "_memcmp": "com.apple.kpi.libkern"}
QUEUE_IMPORTS = {
    "_IOFree": "com.apple.kpi.iokit",
    "_IOMalloc": "com.apple.kpi.iokit",
    "__ZN12IODMACommand12OutputHost64EPS_NS_9Segment64EPvj": "com.apple.kpi.iokit",
    "__ZN12IODMACommand17withSpecificationEPFbPS_NS_9Segment64EPvjEhyNS_14MappingOptionsEyjP8IOMapperS2_": "com.apple.kpi.iokit",
    "__ZN24IOBufferMemoryDescriptor17inTaskWithOptionsEP4taskjmm": "com.apple.kpi.iokit",
    "__ZN8IOMapper7gSystemE": "com.apple.kpi.iokit",
    "__ZNK15OSMetaClassBase8metaCastEPKc": "com.apple.kpi.libkern",
    "__ZNK9IOService10isInactiveEv": "com.apple.kpi.iokit",
    "___bzero": "com.apple.kpi.libkern",
    "___stack_chk_fail": "com.apple.kpi.libkern",
    "___stack_chk_guard": "com.apple.kpi.libkern",
    "_kernel_task": "com.apple.kpi.mach",
    "_memcmp": "com.apple.kpi.libkern",
    "_memcpy": "com.apple.kpi.libkern",
    "_memmove": "com.apple.kpi.libkern",
}
CONTROLLER_OBJECTS = {
    "falcon-boot": ("FalconBootTrace.o", FALCON_OBJECT),
    "falcon-window": ("FalconWindowTrace.o", WINDOW_OBJECT),
    "graphics-window": ("GraphicsWindowTrace.o", GRAPHICS_OBJECT),
    "bound-window": ("BoundWindowTrace.o", BOUND_OBJECT),
}
FALCON_IMPORTS = {"___bzero", "___stack_chk_fail", "___stack_chk_guard", "_memcmp", "_memcpy"}
LEAD_SYMBOL = "__ZN11IOPCIDevice16setBusLeadEnableEb"
ACK_SYMBOL = "__ZN9IOService22acknowledgePowerChangeEPS_"
COLD_COPY_IMPORTS = {
    **PMU_POST_IMPORTS,
    **QUEUE_IMPORTS,
    ACK_SYMBOL: "com.apple.kpi.iokit",
}
COLD_BANK_IMPORTS = COLD_COPY_IMPORTS | {
    "_SHA256_"+op: "com.apple.kpi.libkern" for op in ("Init", "Update", "Final")
}
COLD_WATCH_IMPORTS = COLD_BANK_IMPORTS | {
    "__ZN9IOService24registerInterestedDriverEPS_": "com.apple.kpi.iokit",
    "__ZN9IOService26deRegisterInterestedDriverEPS_": "com.apple.kpi.iokit",
}
CONFIG_READS = {"__ZN11IOPCIDevice19extendedConfigRead8Ey",
                "__ZN11IOPCIDevice20extendedConfigRead16Ey",
                "__ZN11IOPCIDevice20extendedConfigRead32Ey"}


def verify_copy(path):
    _object(path, "copy", "CopyPreflight.o", COPY_OBJECT, COPY_PROVIDERS,
            {LEAD_SYMBOL: "com.apple.iokit.IOPCIFamily", ENTRY_SYMBOL: "com.apple.kpi.iokit",
             ACK_SYMBOL: "com.apple.kpi.iokit"})


def verify_acr(path):
    owners = {n: "com.apple.iokit.IOPCIFamily" for n in CONFIG_READS}
    owners[ENTRY_SYMBOL] = "com.apple.kpi.iokit"
    _object(path, "ACR", "AcrPreflight.o", ACR_OBJECT, ACR_PROVIDERS, owners,
            forbidden={LEAD_SYMBOL, ACK_SYMBOL})


def verify_pmu_port(path):
    _object(path, "PPWR", "PmuPortTrace.o", PMU_PORT_OBJECT,
            Counter(PMU_PORT_IMPORTS.values()), PMU_PORT_IMPORTS,
            forbidden={LEAD_SYMBOL, ACK_SYMBOL})


def verify_pmu_host(path):
    _object(path, "PPWR host", "PmuHostTrace.o", PMU_HOST_OBJECT,
            Counter(PMU_HOST_IMPORTS.values()), PMU_HOST_IMPORTS,
            forbidden={LEAD_SYMBOL, ACK_SYMBOL})


def verify_pmu_poll(path):
    # Same three locking/delay KPIs. Do not accept the IRQ object's digest.
    _object(path, "PPWR polling", "PmuPollTrace.o", PMU_POLL_OBJECT,
            Counter(PMU_HOST_IMPORTS.values()), PMU_HOST_IMPORTS,
            forbidden={LEAD_SYMBOL, ACK_SYMBOL})


def verify_pmu_decode(path):
    _object(path, "PPWR cold decode", "PmuDecodeTrace.o", PMU_DECODE_OBJECT,
            Counter(PMU_DECODE_IMPORTS.values()), PMU_DECODE_IMPORTS,
            forbidden={LEAD_SYMBOL, ACK_SYMBOL})


def verify_pmu_post(path):
    _object(path, "PPWR post survey", "PmuPostTrace.o", PMU_POST_OBJECT,
            Counter(PMU_POST_IMPORTS.values()), PMU_POST_IMPORTS,
            forbidden={LEAD_SYMBOL, ACK_SYMBOL})


def verify_pmu_routes(path):
    _object(path, "PPWR queue survey", "PmuRoutesTrace.o", PMU_ROUTES_OBJECT,
            Counter(PMU_ROUTES_IMPORTS.values()), PMU_ROUTES_IMPORTS,
            forbidden={LEAD_SYMBOL, ACK_SYMBOL})


def verify_cold_copy(path):
    _object(path, "cold copy", "ColdCopy.o", COLD_COPY_OBJECT,
            Counter(COLD_COPY_IMPORTS.values()), COLD_COPY_IMPORTS)


def verify_cold_job(path):
    _object(path, "combined cold job", "ColdJob.o", COLD_JOB_OBJECT,
            Counter(COLD_COPY_IMPORTS.values()), COLD_COPY_IMPORTS)


def verify_cold_data(path):
    _object(path, "partial DMEM cold job", "ColdData.o", COLD_DATA_OBJECT,
            Counter(COLD_COPY_IMPORTS.values()), COLD_COPY_IMPORTS)


def verify_cold_bank(path):
    _object(path, "reviewed-bank cold job", "ColdBank.o", COLD_BANK_OBJECT,
            Counter(COLD_BANK_IMPORTS.values()), COLD_BANK_IMPORTS)


def verify_cold_open(path):
    _object(path, "cold PCI owner", "ColdOpen.o", COLD_OPEN_OBJECT,
            Counter(COLD_BANK_IMPORTS.values()), COLD_BANK_IMPORTS)


def verify_cold_watch(path):
    _object(path, "cold power interest", "ColdWatch.o", COLD_WATCH_OBJECT,
            Counter(COLD_WATCH_IMPORTS.values()), COLD_WATCH_IMPORTS)


def verify_cold_service(path, *, build=False):
    _service(path, "callback service", "ColdServiceDriver.o", COLD_SERVICE_OBJECT, build)


def verify_cold_surface(path, *, build=False):
    _service(path, "Surface callback service", "ColdSurfaceDriver.o", COLD_SURFACE_OBJECT, build)


def verify_nested_copy(path, *, build=False):
    _service(path, "nested Surface copy", "NestedCopy.o", NESTED_COPY_OBJECT, build)


def verify_nested(path, *, build=False, power=False, port=False, poll=False,
                  decode=False, post=False, load=False, routes=False):
    names = FALCON_IMPORTS | {"_SHA256_Init", "_SHA256_Update", "_SHA256_Final"}
    owners = {name: "com.apple.kpi.libkern" for name in names}
    if routes:
        owners.update(PMU_ROUTES_IMPORTS)
        role, name, pin = "nested idle queue survey", "NestedRoutes.o", NESTED_ROUTES_OBJECT
    elif load:
        owners.update(PMU_POST_IMPORTS)
        role, name, pin = "nested single-word load", "NestedLoad.o", NESTED_LOAD_OBJECT
    elif post:
        owners.update(PMU_POST_IMPORTS)
        role, name, pin = "nested post inventory", "NestedPost.o", NESTED_POST_OBJECT
    elif decode:
        owners.update(PMU_DECODE_IMPORTS)
        role, name, pin = "nested PPWR decode", "NestedDecode.o", NESTED_DECODE_OBJECT
    elif poll:
        owners.update(PMU_HOST_IMPORTS)
        role, name, pin = "nested PPWR polling", "NestedPoll.o", NESTED_POLL_OBJECT
    elif port:
        owners.update(PMU_PORT_IMPORTS)
        role, name, pin = "nested PPWR port", "NestedPort.o", NESTED_PORT_OBJECT
    elif power:
        role, name, pin = "nested PPWR sequencer", "NestedPmu.o", NESTED_PMU_OBJECT
    else:
        role, name, pin = "nested DEVINIT transcript", "NestedDriver.o", NESTED_OBJECT
    _object(path, role, name, pin,
            Counter(owners.values()), owners, forbidden={LEAD_SYMBOL, ACK_SYMBOL}, build=build)


def _service(path, label, filename, expected, build):
    owners = COLD_WATCH_IMPORTS.copy()
    counts = Counter(owners.values())
    counts.update({"com.apple.kpi.iokit": 232, "com.apple.kpi.libkern": 54})

    def service_table(required):
        extra = required - COLD_WATCH_IMPORTS.keys()
        if sha256("\n".join(sorted(extra)).encode("ascii")).hexdigest() != COLD_SERVICE_ADDITIONS:
            raise ValueError("Unexpected GP106 callback service imports")
        # Only classify the pinned set. Dispatch resolves in libkern on
        # this kernel collection despite its IOService name.
        libkern = ("__ZN8OSObject", "__ZNK8OSObject", "__ZN11OSMetaClass",
                   "__ZNK11OSMetaClass", "__ZN15OSMetaClassBase", "__ZNK15OSMetaClassBase")
        for name in extra:
            kernel = name.startswith(libkern) or name == "__ZN9IOService8DispatchE5IORPC"
            owners[name] = "com.apple.kpi.libkern" if kernel else "com.apple.kpi.iokit"

    _object(path, label, filename, expected, counts, owners, table=service_table, build=build)


def verify_queue(path):
    _object(path, "queue", "QueueWindowTrace.o", QUEUE_OBJECT,
            Counter(QUEUE_IMPORTS.values()), QUEUE_IMPORTS)


def verify_training(path):
    _object(path, "training", "TrainingWindowTrace.o", TRAINING_OBJECT,
            Counter(QUEUE_IMPORTS.values()), QUEUE_IMPORTS)


def verify_upload(path):
    _object(path, "upload", "UploadWindowTrace.o", UPLOAD_OBJECT,
            Counter(QUEUE_IMPORTS.values()), QUEUE_IMPORTS)


def verify_sync(path, mode):
    imports = QUEUE_IMPORTS | {"_IODelay": "com.apple.kpi.iokit"}
    label = mode.removesuffix("-window")
    if label in ("card", "instance", "record"):
        imports.update({key: PMU_PORT_IMPORTS[key] for key in CONFIG_READS | {
            "__ZN15OSMetaClassBase12safeMetaCastEPKS_PK11OSMetaClass",
            "__ZN18IOMemoryDescriptor19createMappingInTaskEP4taskyjyy", "__ZN8IOMapper9metaClassE"}})
        imports[ENTRY_SYMBOL] = "com.apple.kpi.iokit"
        imports["___cxa_pure_virtual"] = "com.apple.kpi.libkern"
    if label == "record":
        imports.update({"_SHA256_"+op: "com.apple.kpi.libkern" for op in ("Init", "Update", "Final")})
    pin = {"sync": SYNC_OBJECT, "ports": PORTS_OBJECT, "resident": RESIDENT_OBJECT,
           "device": DEVICE_OBJECT, "card": CARD_OBJECT, "instance": INSTANCE_OBJECT, "record": RECORD_OBJECT}[label]
    _object(path, label, label.title()+"WindowTrace.o", pin, Counter(imports.values()), imports)


def verify_falcon(path, *, mode="falcon-boot"):
    lib = "com.apple.kpi.libkern"
    if mode not in CONTROLLER_OBJECTS:
        raise ValueError("Choose one controller object")
    name, pin = CONTROLLER_OBJECTS[mode]
    _object(path, "Falcon", name, pin, {lib: len(FALCON_IMPORTS)},
            {name: lib for name in FALCON_IMPORTS})


def verify_one_imports(providers):
    digest = {"_SHA256_Init","_SHA256_Update","_SHA256_Final"}
    prior = providers.keys() - digest
    if (any(providers.get(k)!="com.apple.kpi.libkern" for k in digest) or len(prior)!=326 or
            sha256("\n".join(sorted(prior)).encode("ascii")).hexdigest()!=AUDIT_IMPORTS):
        raise ValueError("Unexpected One board comparison imports")


def verify_capture_imports(providers):
    # The two overrides replace inherited vtable entries. No new PCI,
    # mapping, DMA or power-control call is needed for the private copy.
    extra = {"__ZN6OSData9withBytesEPKvj": "com.apple.kpi.libkern",
             "_proc_selfpid": "com.apple.kpi.bsd"}
    removed = {"__ZNK15IORegistryEntry12copyPropertyEPKc", "__ZN9IOService4freeEv", "_kOSBooleanFalse"}
    if removed.intersection(providers) or any(providers.get(k) != v for k, v in extra.items()):
        raise ValueError("Unexpected Surface capture import change")
    verify_one_imports({k:v for k,v in providers.items() if k not in extra} | dict.fromkeys(removed))


def verify_power_imports(providers):
    # The status-only path drops the old board pre-OS boolean. There
    # should be no new PCI, clock, mapping, checksum or DMA imports.
    prior = set(providers) | {"_kOSBooleanFalse"}
    if (len(providers)!=325 or len(prior)!=326 or
            sha256("\n".join(sorted(prior)).encode("ascii")).hexdigest()!=AUDIT_IMPORTS):
        raise ValueError("Unexpected status reader imports")


def word_table(required):
    # Remove only the extra 16-bit writer. Pin every other name to the
    # deployed audit binary, including the original mapper and power calls.
    prior = required - {WORD_WRITE}
    if (WORD_WRITE not in required or len(prior)!=326 or
            sha256("\n".join(sorted(prior)).encode("ascii")).hexdigest()!=AUDIT_IMPORTS):
        raise ValueError("Review the diagnostic PCI accessors and imports")


def verify_word(path, *, build=False):
    owners = {n: "com.apple.iokit.IOPCIFamily" for n in CONFIG_READS | {WORD_WRITE}}
    owners[ACK_SYMBOL] = "com.apple.kpi.iokit"
    counts = {"com.apple.kpi."+name:n for name,n in zip(("iokit","libkern","mach","bsd"),AUDIT[2])}
    counts["com.apple.iokit.IOPCIFamily"] = 5
    _object(path, "diagnostic command", "WordReview.o", WORD_OBJECT, counts, owners,
            forbidden={LEAD_SYMBOL}, table=word_table, build=build)


def verify_power_visit(path, *, build=False):
    def names(required):
        if sha256("\n".join(sorted(required)).encode("ascii")).hexdigest() != POWER_VISIT_NAMES:
            raise ValueError("Changed power visit imports")

    owners = {k: v for k, v in PMU_PORT_IMPORTS.items() if k not in {"___bzero", "_memcpy"}}
    owners[ACK_SYMBOL] = "com.apple.kpi.iokit"
    owners["_IOSleep"] = "com.apple.kpi.iokit"
    counts = {"com.apple.kpi.iokit": 241, "com.apple.kpi.libkern": 61,
              "com.apple.iokit.IOPCIFamily": 3, "com.apple.kpi.mach": 3}
    _object(path, "power visit", "PowerVisitDriver.o", POWER_VISIT_OBJECT, counts, owners,
            forbidden={LEAD_SYMBOL, WORD_WRITE}, table=names, build=build, providers=POWER_VISIT_PROVIDERS)


def _object(path, label, filename, expected, counts, owners, forbidden=frozenset(), *,
            table=None, build=False, providers=None):
    """Check the preflight object against the qualification driver's library declaration."""
    path = path.absolute()
    if (path.name != filename or path.resolve(strict=True) != path or
            not path.is_file() or digest(path) != expected):
        raise ValueError(f"Expected the reviewed GP106 {label} object")
    info = (Path(__file__).resolve().parents[1]/"gpu/gp106/Qualification.plist").read_bytes()
    if sha256(info).hexdigest() != BUILDS["OrchardGP106Qualification"][0]:
        raise ValueError("Changed qualification library declaration")
    libraries = plistlib.loads(info)["OSBundleLibraries"]
    required = nm(path, "-ju")
    if len(required) != sum(counts.values()) or not set(owners) <= required or forbidden & required:
        raise ValueError(f"Unexpected GP106 {label} imports")
    if table is not None:
        table(required)
    if build:
        if digest(path)!=expected:
            raise ValueError("Object changed during import review")
        print(f"Matched pinned {label} object and {len(required)} names. Boot import check still required.")
        return
    found = check(reference_report(required, libraries), required, libraries)
    if providers is not None:
        rows = "\n".join(n + " " + found[n] for n in sorted(required))
        if sha256(rows.encode("ascii")).hexdigest() != providers:
            raise ValueError(f"Changed GP106 {label} providers")
    if (Counter(found.values()) != counts or any(found[n] != provider for n, provider in owners.items())
            or digest(path) != expected):
        raise ValueError(f"{label} providers or object changed")
    print(f"GP106 {label}: matched object and {len(found)} boot imports. No driver packaged or loaded.")


def _reviewed(bundle, *, capacity=False, survey=False, board=False, paths=False, drain=False, lease=False,
              host_survey=False, sizing=False, pmu=False, audit=False, pace=False, owner=False, mirror=False, span=False, proof=False, step=False, bridge=False, dock=False, one=False, capture=False,
              power_state=False, power_fenced=False, power_settle=False, power_limits=False, power_lines=False):
    bundle = bundle.absolute()
    name = bundle.stem
    if bundle.name != name+".kext" or name not in BUILDS or bundle.resolve(strict=True) != bundle:
        raise ValueError("Expected a local GP106 trial bundle without symlinks")
    modes = [build for enabled, build in ((capacity, CAPACITY), (survey, INVENTORY),
                                          (board, BOARD), (paths, PATHS), (drain, DRAIN), (lease, LEASE),
                                          (host_survey, HOST_SURVEY), (sizing, SIZING), (pmu, PMU),
                                          (audit, AUDIT), (pace, PACE), (owner, OWNER), (mirror, MIRROR), (span, SPAN), (proof, PROOF), (step, STEP), (bridge, BRIDGE), (dock, DOCK), (one, ONE), (capture, CAPTURE),
                                          (power_state, POWER_STATE), (power_fenced, POWER_FENCED),
                                          (power_settle, POWER_SETTLE), (power_limits, POWER_LIMITS),
                                          (power_lines, POWER_LINES))
             if enabled]
    if len(modes) > 1 or (modes and name != "OrchardGP106Qualification"):
        raise ValueError("Choose one separate qualification build")
    info, executable, counts = modes[0] if modes else BUILDS[name]
    files = {"Contents/Info.plist": info, "Contents/MacOS/"+name: executable}
    if inventory(bundle) != files:
        raise ValueError("GP106 bundle differs from reviewed build")
    return files,counts


def verify(bundle, *, capacity=False, survey=False, board=False, paths=False, drain=False, lease=False,
           host_survey=False, sizing=False, pmu=False, audit=False, pace=False, owner=False, mirror=False, span=False, proof=False, step=False, bridge=False, dock=False, one=False, capture=False,
           power_state=False, power_fenced=False, power_settle=False, power_limits=False, power_lines=False):
    bundle = bundle.absolute()
    files,counts = _reviewed(bundle,capacity=capacity,survey=survey,board=board,paths=paths,
                             drain=drain,lease=lease,host_survey=host_survey,sizing=sizing,pmu=pmu,
                             audit=audit,pace=pace,owner=owner,mirror=mirror,span=span,proof=proof,step=step,bridge=bridge,dock=dock,one=one,capture=capture,
                             power_state=power_state,power_fenced=power_fenced,power_settle=power_settle,
                             power_limits=power_limits,power_lines=power_lines)
    providers = resolve(bundle)
    if one:
        verify_one_imports(providers)
    if capture:
        verify_capture_imports(providers)
    if power_settle or power_limits or power_lines:
        prior = dict(providers)
        if prior.pop("_IOSleep", None) != "com.apple.kpi.iokit":
            raise ValueError("Unverified power settle timer")
        verify_power_imports(prior)
    if power_state or power_fenced:
        verify_power_imports(providers)
    expected = {"com.apple.kpi."+key: n for key, n in zip(("iokit", "libkern", "mach", "bsd"), counts) if n}
    expected["com.apple.iokit.IOPCIFamily"] = 4
    if Counter(providers.values()) != expected or inventory(bundle) != files:
        raise ValueError("GP106 import providers or bundle changed")
    print(f"{bundle.stem}: matched plist, executable and {len(providers)} boot imports. No driver load or hardware test.")
    return files


def check_build(mode,bundle):
    """Compare bytes without requiring the build host to have the target BootKC."""
    if (bundle.name!="OrchardGP106Qualification.kext" or
            mode not in ("qualification","capacity","inventory","board","paths","drain",
                         "lease","host-survey","sizing","pmu","audit","pace","owner","mirror","span","proof","step","bridge","dock","one","capture","power-state","power-fenced","power-settle","power-limits","power-lines")):
        raise ValueError("Expected a named qualification build")
    _reviewed(bundle,capacity=mode=="capacity",survey=mode=="inventory",board=mode=="board",
              paths=mode=="paths",drain=mode=="drain",lease=mode=="lease",
              host_survey=mode=="host-survey",sizing=mode=="sizing",pmu=mode=="pmu",audit=mode=="audit",
              pace=mode=="pace",owner=mode=="owner",mirror=mode=="mirror",span=mode=="span",proof=mode=="proof",step=mode=="step",bridge=mode=="bridge",dock=mode=="dock",one=mode=="one",capture=mode=="capture",
              power_state=mode=="power-state",power_fenced=mode=="power-fenced",power_settle=mode=="power-settle",
              power_limits=mode=="power-limits",power_lines=mode=="power-lines")
    print(f"Matched pinned {mode} executable and plist. Boot import verification remains separate.")


if __name__ == "__main__":
    import argparse
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode")
    parser.add_argument("bundle",type=Path)
    args=parser.parse_args()
    if args.mode in ("audit-word", "audit-word-build"):
        verify_word(args.bundle, build=args.mode=="audit-word-build")
    elif args.mode in ("power-visit", "power-visit-build"):
        verify_power_visit(args.bundle, build=args.mode=="power-visit-build")
    elif args.mode == "copy":
        verify_copy(args.bundle)
    elif args.mode == "acr-memory":
        verify_acr(args.bundle)
    elif args.mode == "pmu-port":
        verify_pmu_port(args.bundle)
    elif args.mode == "pmu-host":
        verify_pmu_host(args.bundle)
    elif args.mode == "pmu-poll":
        verify_pmu_poll(args.bundle)
    elif args.mode == "pmu-decode":
        verify_pmu_decode(args.bundle)
    elif args.mode == "pmu-post":
        verify_pmu_post(args.bundle)
    elif args.mode == "pmu-routes":
        verify_pmu_routes(args.bundle)
    elif args.mode == "cold-copy":
        verify_cold_copy(args.bundle)
    elif args.mode == "cold-job":
        verify_cold_job(args.bundle)
    elif args.mode == "cold-data":
        verify_cold_data(args.bundle)
    elif args.mode == "cold-bank":
        verify_cold_bank(args.bundle)
    elif args.mode == "cold-open":
        verify_cold_open(args.bundle)
    elif args.mode == "cold-watch":
        verify_cold_watch(args.bundle)
    elif args.mode in ("cold-service", "cold-service-build"):
        verify_cold_service(args.bundle, build=args.mode=="cold-service-build")
    elif args.mode in ("cold-surface", "cold-surface-build"):
        verify_cold_surface(args.bundle, build=args.mode=="cold-surface-build")
    elif args.mode in ("nested", "nested-build"):
        verify_nested(args.bundle, build=args.mode=="nested-build")
    elif args.mode in ("nested-pmu", "nested-pmu-build"):
        verify_nested(args.bundle, power=True, build=args.mode=="nested-pmu-build")
    elif args.mode in ("nested-port", "nested-port-build"):
        verify_nested(args.bundle, port=True, build=args.mode=="nested-port-build")
    elif args.mode in ("nested-poll", "nested-poll-build"):
        verify_nested(args.bundle, poll=True, build=args.mode=="nested-poll-build")
    elif args.mode in ("nested-decode", "nested-decode-build"):
        verify_nested(args.bundle, decode=True, build=args.mode=="nested-decode-build")
    elif args.mode in ("nested-post", "nested-post-build"):
        verify_nested(args.bundle, post=True, build=args.mode=="nested-post-build")
    elif args.mode in ("nested-load", "nested-load-build"):
        verify_nested(args.bundle, load=True, build=args.mode=="nested-load-build")
    elif args.mode in ("nested-copy", "nested-copy-build"):
        verify_nested_copy(args.bundle, build=args.mode=="nested-copy-build")
    elif args.mode in ("nested-routes", "nested-routes-build"):
        verify_nested(args.bundle, routes=True, build=args.mode=="nested-routes-build")
    elif args.mode == "queue-window":
        verify_queue(args.bundle)
    elif args.mode == "training-window":
        verify_training(args.bundle)
    elif args.mode == "upload-window":
        verify_upload(args.bundle)
    elif args.mode in ("sync-window", "ports-window", "resident-window",
                       "device-window", "card-window", "instance-window", "record-window"):
        verify_sync(args.bundle, args.mode)
    elif args.mode in CONTROLLER_OBJECTS:
        verify_falcon(args.bundle, mode=args.mode)
    else:
        check_build(args.mode,args.bundle)
