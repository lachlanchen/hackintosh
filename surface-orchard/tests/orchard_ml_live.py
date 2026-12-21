"""Opt-in ABI check, run by tools/build_orchard_ml.py with the pinned Python client."""
import ctypes
from pathlib import Path
import sys


def main(wheel, library):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
    import check_gpu
    sys.path.insert(0, str(wheel))
    import pynvml as nv

    assert Path(nv.__file__).parent == wheel
    nv.nvmlLib = ctypes.CDLL(str(library))
    first = check_gpu.pci_snapshot()
    nv.nvmlInitWithFlags(nv.NVML_INIT_FLAG_NO_GPUS)
    try:
        version = nv.nvmlSystemGetNVMLVersion()
        assert version.startswith("OrchardML PCI ")
        count = nv.nvmlDeviceGetCount()
        assert count == int(first is not None)
        if count:
            device = nv.nvmlDeviceGetHandleByIndex(0)
            pci = nv.nvmlDeviceGetPciInfo(device)
            for address in (pci.busIdLegacy, pci.busId):
                alias = nv.nvmlDeviceGetHandleByPciBusId(address)
                assert nv.nvmlDeviceGetIndex(alias) == 0
            values = (nv.nvmlDeviceGetName(device), pci.busId, f"0x{pci.pciDeviceId:08X}",
                      f"0x{pci.pciSubSystemId:08X}", nv.nvmlDeviceGetCurrPcieLinkGeneration(device),
                      nv.nvmlDeviceGetCurrPcieLinkWidth(device), nv.nvmlDeviceGetMaxPcieLinkGeneration(device),
                      nv.nvmlDeviceGetMaxPcieLinkWidth(device))
            assert dict(zip(check_gpu.PCI_FIELDS, values)) == first[2]
            for query in (nv.nvmlDeviceGetMemoryInfo, nv.nvmlDeviceGetCudaComputeCapability):
                try:
                    query(device)
                except nv.NVMLError_NotSupported:
                    continue
                raise AssertionError("PCI-only library returned unsupported GPU data")
        else:
            try:
                nv.nvmlDeviceGetHandleByIndex(0)
            except nv.NVMLError_InvalidArgument:
                pass
            else:
                raise AssertionError("Unexpected handle on empty PCI link")
    finally:
        nv.nvmlShutdown()
    assert first == check_gpu.pci_snapshot()
    print(f"{version}: live macOS and nvidia-ml-py agree on {count} Surface GP106 device(s).")


if __name__ == "__main__":
    main(*map(Path, sys.argv[1:]))
