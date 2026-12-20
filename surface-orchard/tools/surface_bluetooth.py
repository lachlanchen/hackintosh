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


def payload():
    # Codeless. Match the observed internal device, not Bluetooth devices in
    # general. Do not change USB descriptors, device IDs, entitlements or power.
    name = BUNDLE.split(".")[0]
    personality = dict(MATCH, CFBundleIdentifier="com.apple.driver.AppleUSBHostMergeProperties",
                       IOClass="AppleUSBHostMergeProperties", IOProviderClass="IOUSBHostDevice",
                       IOPropertyMatch=PROPERTIES | {"USB Product Name":PRODUCT},
                       IOProviderMergeProperties={"USB Product Name":HCI,MARKER:"hs06-v1"})
    return plistlib.dumps(dict(CFBundleIdentifier="art.lazying.driver."+name,
                               CFBundleName=name,CFBundleInfoDictionaryVersion="6.0",
                               CFBundlePackageType="KEXT", CFBundleVersion="1.0.0",
                               CFBundleShortVersionString="1.0.0",OSBundleRequired="Root",
                               IOKitPersonalities={"Surface Book 2 internal HCI":personality}))


def extend(data):
    cfg=plistlib.loads(data)
    entries=cfg["Kernel"]["Add"]
    names=[item["BundlePath"] for item in entries]
    if (BUNDLE in names or any(names.count(name)!=1 or not entries[names.index(name)]["Enabled"]
                               for name in ("USBPorts.kext","BlueToolFixup.kext"))):
        raise ValueError("Need the original Bluetooth and port map, without a second HCI entry")
    entries.append(dict(Arch="x86_64", BundlePath=BUNDLE, Comment="Internal Marvell USB HCI, HS06 only",
                        Enabled=True, ExecutablePath="", MinKernel="24.6.0", MaxKernel="24.6.0",
                        PlistPath="Contents/Info.plist"))
    return plistlib.dumps(cfg, sort_keys=False)


def selection(ports):
    """Report only the matching class, never the USB tree or a peripheral name."""
    devices = [(port,node) for port in ports for node in port.get("IORegistryEntryChildren",[])
               if node.get("idVendor")==MATCH["idVendor"] and node.get("idProduct")==MATCH["idProduct"]]
    if not devices:
        return "absent"
    if len(devices)!=1:
        return "ambiguous"
    port,node=devices[0]
    expected = {"IOObjectClass":"AppleUSB20XHCIPort","IORegistryEntryName":"HS06",
                "UsbConnector":255,"locationID":PORT}
    device = MATCH | PROPERTIES | {"IOObjectClass":"IOUSBHostDevice"}
    if any(type(actual.get(key)) is not type(value) or actual[key]!=value
           for actual,template in ((port,expected),(node,device)) for key,value in template.items()):
        return "unconfirmed"
    if node.get("USB Product Name")==PRODUCT and MARKER not in node:
        return "original"
    if node.get("USB Product Name")==HCI and node.get(MARKER)=="hs06-v1":
        return "selected"
    return "unconfirmed"
