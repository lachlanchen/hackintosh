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
AUDIT_IMPORTS = "1e3f0ff58c979a7c6d047edca1761d98ae128dd07bd353844313fc2e67af5696"
WORD_OBJECT = "cc3b8b4a4d07c1d836592f5248756984d996428d57545187ad975467afd506f8"
WORD_WRITE = "__ZN11IOPCIDevice21extendedConfigWrite16Eyt"


COPY_OBJECT = "05460add24b1907f4905281993381845feb8939b35a11cf3b2a31575143f580e"
COPY_PROVIDERS = {"com.apple.kpi.iokit": 12, "com.apple.kpi.libkern": 8,
                  "com.apple.kpi.mach": 3, "com.apple.iokit.IOPCIFamily": 4}
ACR_OBJECT = "8873cc4024b4c68d7563e6ee1d5a8ce85dd5517a9e82aa391284f379cf7fd962"
ACR_PROVIDERS = {"com.apple.kpi.iokit": 9, "com.apple.kpi.libkern": 8,
                 "com.apple.kpi.mach": 1, "com.apple.iokit.IOPCIFamily": 3}
FALCON_OBJECT = "49c0ddd262a1b11509bb91132011951f5b047c1b6e8bfd59f0450624d8f9f013"
WINDOW_OBJECT = "f4b4ca04c6e5b3146ea196064896ab31d2653aaa98a01e3d5c21846c3d050f9a"
GRAPHICS_OBJECT = "b62cce6445bfe6e8af0824cdb2eae234528daddde620b641fe2b96068c031584"
BOUND_OBJECT = "f198df31d5ce5f293dfbe94808a01a690654c7f0b6b0f9741317967cd4ba281b"
QUEUE_OBJECT = "ece0bbc0e30a3deee073cf95b743fa002d8d5c1f279f7e674f0a34f63a824642"
TRAINING_OBJECT = "700b875c2e11ad2fd1490e115881ba6ad17b008bc43ea66d179d3116372931d7"
UPLOAD_OBJECT = "1c33f67c21c281ab4512659792b2ac339d23a9aaf5e20bcb6a305b548339aecc"
PMU_PORT_OBJECT = "2bb8e79fe8dca6b1e7b857eea40b8f53284b11fe86fed501bf4f9ec00a8d9794"
PMU_HOST_OBJECT = "0933d3f9e189db1219965fc3ff3efed914aab6ea6f7230020213e02d40f9d9ef"
PMU_POLL_OBJECT = "20df77a9e7511ee49338208f20e119763dc84c35d96c6041d5715152cad286dd"
PMU_DECODE_OBJECT = "48f77699e7fff1a31b689d350509367aeb96628b598d8a4075f6dfc656e91a82"
PMU_POST_OBJECT = "9ed2ca387af849598ae3cf992bbb5dde0a75d4523b3ca8e1929bf261a1660fcc"
PMU_ROUTES_OBJECT = "e5720c3ea4abf6758dbcd63ce0b9a28bccb0c5961c206c78dd35484a7502423d"
COLD_COPY_OBJECT = "2a282a6bb57f85e2f26735515ef3062832fd9dcf07890b469526802de3b7b08d"
COLD_JOB_OBJECT = "a1d6dbc30e4b0149d685e7ac90b06638e185a1e1c11fa21bbdc971754f4c4757"
COLD_DATA_OBJECT = "29963f7f6559c6f0649b836b886b16edb80be3b8feff4a254f55805b78755443"
COLD_BANK_OBJECT = "22ba8f4dc83ac0684a32178c46d39b1d479ecd937b147ebc9a87b4f946136f4c"
COLD_OPEN_OBJECT = "2360bf8ee949d75a03da4933a1d35361598b725c246fa176206b231a91cd66ce"
COLD_WATCH_OBJECT = "687198d82dc63f828d0dd999f8f05152fe70bb11b1b485df9f9149fce1721fe4"
COLD_SERVICE_OBJECT = "af809d842c2ea7ba81afac9f6eaad4f1bea9955a10893bf3f41663396ff91bcc"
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

    _object(path, "callback service", "ColdServiceDriver.o", COLD_SERVICE_OBJECT,
            counts, owners, table=service_table, build=build)


def verify_queue(path):
    _object(path, "queue", "QueueWindowTrace.o", QUEUE_OBJECT,
            Counter(QUEUE_IMPORTS.values()), QUEUE_IMPORTS)


def verify_training(path):
    _object(path, "training", "TrainingWindowTrace.o", TRAINING_OBJECT,
            Counter(QUEUE_IMPORTS.values()), QUEUE_IMPORTS)


def verify_upload(path):
    _object(path, "upload", "UploadWindowTrace.o", UPLOAD_OBJECT,
            Counter(QUEUE_IMPORTS.values()), QUEUE_IMPORTS)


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


def _object(path, label, filename, expected, counts, owners, forbidden=frozenset(), *, table=None, build=False):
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
    if (Counter(found.values()) != counts or any(found[n] != provider for n, provider in owners.items())
            or digest(path) != expected):
        raise ValueError(f"{label} providers or object changed")
    print(f"GP106 {label}: matched object and {len(found)} boot imports. No driver packaged or loaded.")


def _reviewed(bundle, *, capacity=False, survey=False, board=False, paths=False, drain=False, lease=False,
              host_survey=False, sizing=False, pmu=False, audit=False, pace=False, owner=False, mirror=False, span=False, proof=False, step=False, bridge=False, dock=False, one=False):
    bundle = bundle.absolute()
    name = bundle.stem
    if bundle.name != name+".kext" or name not in BUILDS or bundle.resolve(strict=True) != bundle:
        raise ValueError("Expected a local GP106 trial bundle without symlinks")
    modes = [build for enabled, build in ((capacity, CAPACITY), (survey, INVENTORY),
                                          (board, BOARD), (paths, PATHS), (drain, DRAIN), (lease, LEASE),
                                          (host_survey, HOST_SURVEY), (sizing, SIZING), (pmu, PMU),
                                          (audit, AUDIT), (pace, PACE), (owner, OWNER), (mirror, MIRROR), (span, SPAN), (proof, PROOF), (step, STEP), (bridge, BRIDGE), (dock, DOCK), (one, ONE))
             if enabled]
    if len(modes) > 1 or (modes and name != "OrchardGP106Qualification"):
        raise ValueError("Choose one separate qualification build")
    info, executable, counts = modes[0] if modes else BUILDS[name]
    files = {"Contents/Info.plist": info, "Contents/MacOS/"+name: executable}
    if inventory(bundle) != files:
        raise ValueError("GP106 bundle differs from reviewed build")
    return files,counts


def verify(bundle, *, capacity=False, survey=False, board=False, paths=False, drain=False, lease=False,
           host_survey=False, sizing=False, pmu=False, audit=False, pace=False, owner=False, mirror=False, span=False, proof=False, step=False, bridge=False, dock=False, one=False):
    bundle = bundle.absolute()
    files,counts = _reviewed(bundle,capacity=capacity,survey=survey,board=board,paths=paths,
                             drain=drain,lease=lease,host_survey=host_survey,sizing=sizing,pmu=pmu,
                             audit=audit,pace=pace,owner=owner,mirror=mirror,span=span,proof=proof,step=step,bridge=bridge,dock=dock,one=one)
    providers = resolve(bundle)
    if one:
        verify_one_imports(providers)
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
                         "lease","host-survey","sizing","pmu","audit","pace","owner","mirror","span","proof","step","bridge","dock","one")):
        raise ValueError("Expected a named qualification build")
    _reviewed(bundle,capacity=mode=="capacity",survey=mode=="inventory",board=mode=="board",
              paths=mode=="paths",drain=mode=="drain",lease=mode=="lease",
              host_survey=mode=="host-survey",sizing=mode=="sizing",pmu=mode=="pmu",audit=mode=="audit",
              pace=mode=="pace",owner=mode=="owner",mirror=mode=="mirror",span=mode=="span",proof=mode=="proof",step=mode=="step",bridge=mode=="bridge",dock=mode=="dock",one=mode=="one")
    print(f"Matched pinned {mode} executable and plist. Boot import verification remains separate.")


if __name__ == "__main__":
    import argparse
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode")
    parser.add_argument("bundle",type=Path)
    args=parser.parse_args()
    if args.mode in ("audit-word", "audit-word-build"):
        verify_word(args.bundle, build=args.mode=="audit-word-build")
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
    elif args.mode == "queue-window":
        verify_queue(args.bundle)
    elif args.mode == "training-window":
        verify_training(args.bundle)
    elif args.mode == "upload-window":
        verify_upload(args.bundle)
    elif args.mode in CONTROLLER_OBJECTS:
        verify_falcon(args.bundle, mode=args.mode)
    else:
        check_build(args.mode,args.bundle)
