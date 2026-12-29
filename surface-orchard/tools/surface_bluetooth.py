"""USB-only Sequoia test: identify the Surface's internal Marvell Bluetooth HCI."""
import plistlib

BUNDLE = "OrchardBluetooth.kext"
PLIST = "Kexts/" + BUNDLE + "/Contents/Info.plist"
PRODUCT = "Bluetooth and Wireless LAN Composite Device"
HCI = "Bluetooth USB Host Controller"
PORT = 0x14300000
MATCH = {"idVendor":0x1286, "idProduct":0x204c, "bcdDevice":0x3201}
PROPERTIES = {"Built-In":True, "locationID":PORT, "USB Vendor Name":"Marvell",
              "bDeviceClass":0xe0, "bDeviceSubClass":1, "bDeviceProtocol":1}
MARKER = "OrchardInternalHCI"
PLUGIN = "as.acidanthera.BlueToolFixup"
COMPOSITE = "com.apple.driver.usb.AppleUSBHostCompositeDevice"
COMBO_MARKER = "hs06-composite-v1"
TWIN_MARKER = "hs06-twin-v1"
PORT_MARKER = "hs06-port-v1"
HOST_MARKER = "hs06-host-v1"
# Registry compatibility value for the generic USB transport.
# Never use this value to identify an actual device, load firmware or open USB.
LEGACY_VENDOR = 0x0a12
KNOWN = ("original", "selected", "composite", "twin", "port", "host")
LABELS = {"twin":"matched", "port":"legacy-compatible", "host":"host-compatible"}
ORIGINAL = "OrchardPhysicalVendor"
CONFIGURED = "configuration 1, HCI and audio present"


def plugin_loaded(output):
    # Missing or incomplete kernel inventory is not evidence of a clean boot.
    lines = output.splitlines()
    if (sum(" as.vit9696.Lilu (1.7.2) " in line for line in lines) != 1 or
            not any(" art.lazying.driver.OrchardFrontVideo " in line for line in lines) or
            any("BTLEAdvFixup" in line for line in lines)):
        raise ValueError("Unrecognized extension inventory")
    rows = [line for line in lines if PLUGIN in line]
    if rows and (len(rows) != 1 or f" {PLUGIN} (2.6.9) " not in rows[0]):
        raise ValueError("Unexpected Bluetooth plugin version")
    return bool(rows)


def payload(*, composite=False, twin=False, port=False, host=False):
    # Codeless. Match the observed internal device, not Bluetooth devices in
    # general. Do not change hardware descriptors, entitlements or power.
    name = BUNDLE.split(".")[0]
    personality = dict(MATCH, CFBundleIdentifier="com.apple.driver.AppleUSBHostMergeProperties",
                       IOClass="AppleUSBHostMergeProperties", IOProviderClass="IOUSBHostDevice",
                       IOPropertyMatch=PROPERTIES | {"USB Product Name":PRODUCT},
                       IOProviderMergeProperties={"USB Product Name":HCI,MARKER:"hs06-v1"})
    personalities = {"Surface Book 2 internal HCI": personality}
    if (host or port) and (twin or not composite or (host and port)):
        raise ValueError("Choose a single composite transport without the internal label")
    if twin and not composite:
        raise ValueError("The legacy alias requires composite configuration")
    if composite:
        # The device reports wireless class 0xe0, not the composite driver's
        # usual class zero. Match the physical device regardless of whether
        # the product-name merge ran first. Do not claim either interface.
        personality["IOProviderMergeProperties"][MARKER] = COMBO_MARKER
        personalities["Surface Book 2 HS06 configuration"] = dict(
            MATCH, CFBundleIdentifier=COMPOSITE, IOClass="AppleUSBHostCompositeDevice",
            IOProviderClass="IOUSBHostDevice", IOPropertyMatch=PROPERTIES.copy())
    if twin or port or host:
        # AppleUSBDevice is a separate legacy registry view. The host
        # properties do not propagate to it even on the same HS06 port.
        if host:
            # Port changed only the legacy nub. The USB selector still saw
            # the host vendor and explicitly rejected it. Keep the physical
            # match separate from either compatibility property.
            alias = {MARKER:HOST_MARKER, ORIGINAL:MATCH["idVendor"], "idVendor":LEGACY_VENDOR}
            personality["IOProviderMergeProperties"] = alias.copy()
            # If matching runs again after the host merge, only the exact
            # marked alias may acquire the same composite driver.
            configured = personalities["Surface Book 2 HS06 configuration"]
            personalities["Surface Book 2 HS06 host configuration"] = configured | {
                "idVendor":LEGACY_VENDOR, "IOPropertyMatch":PROPERTIES | alias | {
                    "USB Product Name":PRODUCT, "kUSBProductString":PRODUCT}}
        elif port:
            # The internal label selects the vendor-specific boot sequence
            # which the Marvell chip rejected on Twin (HCI reason 108).
            personality["IOProviderMergeProperties"] = {MARKER:PORT_MARKER}
            alias = {MARKER:PORT_MARKER, "idVendor":LEGACY_VENDOR}
        else:
            personality["IOProviderMergeProperties"][MARKER] = TWIN_MARKER
            alias = {"USB Product Name":HCI, MARKER:TWIN_MARKER}
        personalities["Surface Book 2 legacy HCI"] = dict(
            MATCH, CFBundleIdentifier="com.apple.driver.AppleUSBMergeNub",
            IOClass="AppleUSBMergeNub", IOProviderClass="IOUSBDevice",
            IOPropertyMatch=PROPERTIES | {"USB Product Name":PRODUCT, "kUSBProductString":PRODUCT},
            IOProviderMergeProperties=alias)
        if host:
            # The legacy client can inherit the compatibility VID when the
            # host merge wins the race. Still require the exact built-in device.
            legacy = personalities["Surface Book 2 legacy HCI"]
            personalities["Surface Book 2 inherited legacy HCI"] = legacy | {"idVendor":LEGACY_VENDOR}
    return plistlib.dumps(dict(CFBundleIdentifier="art.lazying.driver."+name,
                               CFBundleName=name,CFBundleInfoDictionaryVersion="6.0",
                               CFBundlePackageType="KEXT", CFBundleVersion="1.0.0",
                               CFBundleShortVersionString="1.0.0",OSBundleRequired="Root",
                               IOKitPersonalities=personalities))


def extend(data, *, mesh=False):
    cfg=plistlib.loads(data)
    entries=cfg["Kernel"]["Add"]
    names=[item["BundlePath"] for item in entries]
    expected = {"USBPorts.kext":True, "BlueToolFixup.kext":not mesh}
    if (BUNDLE in names or any(names.count(name)!=1 or entries[names.index(name)]["Enabled"] is not flag
                               for name, flag in expected.items())):
        raise ValueError("Need the recorded Bluetooth and port map, without a second HCI entry")
    if mesh:
        from stage_mesh import APPLE, TRANSPORT
        if cfg["NVRAM"]["Add"][APPLE]["boot-args"].split().count(TRANSPORT) != 1:
            raise ValueError("Need Mesh USB transport")
    entries.append(dict(Arch="x86_64", BundlePath=BUNDLE, Comment="Internal Marvell USB HCI, HS06 only",
                        Enabled=True, ExecutablePath="", MinKernel="24.6.0", MaxKernel="24.6.0",
                        PlistPath="Contents/Info.plist"))
    return plistlib.dumps(cfg, sort_keys=False)


def physical_or_marked(node):
    """Include the marked host in busy checks. Never infer one from a CSR VID alone."""
    return (node.get("idProduct") == MATCH["idProduct"] and
            (node.get("idVendor") == MATCH["idVendor"] or node.get(MARKER) == HOST_MARKER))


def candidates(ports):
    return [(p, n) for p in ports for n in p.get("IORegistryEntryChildren", []) if physical_or_marked(n)]


def selection(ports):
    """Report only the matching class, never the USB tree or a peripheral name."""
    devices = candidates(ports)
    if not devices:
        return "absent"
    if len(devices)!=1:
        return "ambiguous"
    port,node=devices[0]
    expected = {"IOObjectClass":"AppleUSB20XHCIPort","IORegistryEntryName":"HS06",
                "UsbConnector":255,"locationID":PORT}
    device = MATCH | PROPERTIES | {"IOObjectClass":"IOUSBHostDevice"}
    if node.get(MARKER) == HOST_MARKER:
        device.update({"idVendor":LEGACY_VENDOR, ORIGINAL:MATCH["idVendor"],
                       "USB Product Name":PRODUCT, "kUSBProductString":PRODUCT})
    if any(type(actual.get(key)) is not type(value) or actual[key]!=value
           for actual,template in ((port,expected),(node,device)) for key,value in template.items()):
        return "unconfirmed"
    if node.get(MARKER) == HOST_MARKER:
        return "host"
    if node.get("USB Product Name")==PRODUCT and MARKER not in node:
        return "original"
    if node.get("USB Product Name")==HCI and node.get(MARKER)=="hs06-v1":
        return "selected"
    if node.get("USB Product Name")==HCI and node.get(MARKER)==COMBO_MARKER:
        return "composite"
    if node.get("USB Product Name")==HCI and node.get(MARKER)==TWIN_MARKER:
        return "twin"
    if node.get("USB Product Name")==PRODUCT and node.get(MARKER)==PORT_MARKER:
        return "port"
    return "unconfirmed"


def legacy_label(ports, aliases):
    """Require both registry views to identify the same physical HS06."""
    profile = selection(ports)
    if profile not in ("composite", *LABELS) or interfaces(ports) != CONFIGURED:
        return "unconfirmed"
    (_, host), = candidates(ports)
    matches = [n for n in aliases if n.get("idProduct") == MATCH["idProduct"] and
               n.get("idVendor") in (MATCH["idVendor"], LEGACY_VENDOR)]
    if len(matches) != 1:
        return "unconfirmed"
    alias, = matches
    a, b = host.get("IORegistryEntryID"), alias.get("IORegistryEntryID")
    if type(a) is not int or type(b) is not int or min(a, b) <= 0 or a == b:
        return "unconfirmed"
    expected = MATCH | PROPERTIES | {"IOObjectClass":"AppleUSBDevice", "kUSBCurrentConfiguration":1,
                                      "kUSBProductString":PRODUCT, "AppleUSBAlternateServiceRegistryID":a}
    if profile == "port" and alias.get(MARKER) == PORT_MARKER:
        expected["idVendor"] = LEGACY_VENDOR
    if profile == "host":
        expected.update({"idVendor":LEGACY_VENDOR, ORIGINAL:MATCH["idVendor"],
                         MARKER:HOST_MARKER, "USB Product Name":PRODUCT})
    reference = host.get("IOServiceLegacyMatchingRegistryID")
    if (type(reference) is not int or reference != b or
            any(type(alias.get(k)) is not type(v) or alias[k] != v for k, v in expected.items())):
        return "unconfirmed"
    if profile == "host":
        return LABELS[profile]
    if alias.get("USB Product Name") == PRODUCT and MARKER not in alias:
        return "original"
    if profile == "port" and alias.get(MARKER) == PORT_MARKER and alias.get("USB Product Name") == PRODUCT:
        return "legacy-compatible"
    if host[MARKER] == TWIN_MARKER and alias.get("USB Product Name") == HCI and alias.get(MARKER) == TWIN_MARKER:
        return "matched"
    return "unconfirmed"


def port_identity(ports):
    """Compare host and alias IDs only after legacy_label validated both."""
    rows = [(node.get("IORegistryEntryID"), node.get("IOServiceLegacyMatchingRegistryID"))
            for port in ports for node in port.get("IORegistryEntryChildren", [])
            if node.get(MARKER) in (PORT_MARKER, HOST_MARKER)]
    return rows[0] if len(rows) == 1 and all(type(n) is int and n > 0 for n in rows[0]) else None


def interfaces(ports):
    """Distinguish USB setup from Apple's controller selection and actual power."""
    if selection(ports) not in KNOWN:
        return "unconfirmed"
    (_, device), = candidates(ports)
    config = device.get("kUSBCurrentConfiguration")
    children = [n for n in device.get("IORegistryEntryChildren", [])
                if n.get("IOObjectClass") == "IOUSBHostInterface"]
    if not children and config is None:
        return "not published"
    if type(config) is not int or config != 1 or len(children) != 2:
        return "unconfirmed"
    expected = {"bConfigurationValue":1, "bInterfaceClass":224, "bInterfaceSubClass":1,
                "bInterfaceProtocol":1}
    if any(type(n.get("bInterfaceNumber")) is not int or
           any(type(n.get(k)) is not int or n[k] != v for k,v in expected.items()) for n in children):
        return "unconfirmed"
    if {n["bInterfaceNumber"] for n in children} != {0,1}:
        return "unconfirmed"
    return CONFIGURED
