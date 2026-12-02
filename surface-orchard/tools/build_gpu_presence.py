"""Compile and simulate the trial AML without executing any physical ACPI methods."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BIN = ROOT / "build/acpica-20241212/generate/unix/bin"
DSDT_HASH = "f7a3650021948bbc32b3ef802833b3f3e04984c78d2f51cc35aef6e03e722929"


def run(*args):
    proc = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=25)
    if proc.returncode:
        raise RuntimeError(proc.stdout[-3000:])
    return proc.stdout


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build(dsdt, output):
    if sha(dsdt) != DSDT_HASH:
        raise ValueError("Unreviewed firmware revision; do not transplant SB2 GPIO selectors")
    if output.exists() or ROOT / "build" not in output.resolve().parents:
        raise ValueError("Specify a new local output under build/")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        work = Path(temp) / "trial"
        work.mkdir()
        for name,source in (("SSDT-OGPU", ROOT / "gpu/acpi/SSDT-OGPU.dsl"),
                            ("mock", ROOT / "tests/gpu_mock_dsdt.dsl")):
            log = run(BIN / "iasl", "-we", "-p", work / name, source)
            if "20241212" not in log or "0 Errors, 0 Warnings" not in log:
                raise RuntimeError("Unexpected compiler or diagnostics")
        aml = work / "SSDT-OGPU.aml"
        raw = aml.read_bytes()
        if (raw[:4] != b"SSDT" or raw[16:24].rstrip(b" \x00") != b"SB2GPON" or
                int.from_bytes(raw[4:8], "little") != len(raw) or sum(raw) & 255):
            raise ValueError("Invalid compiled SSDT")
        # The real DSDT is used for namespace inspection ONLY, never for RUNS.
        ns = run(BIN / "acpiexec", "-di", "-b",
                 r"namespace \_SB.SHPS 1;namespace \_SB.PCI0.RP05 1;find GGIV", dsdt, aml)
        if not all(re.search(p, ns) for p in (
                r"2 ACPI AML tables successfully", r'_HID String[^\n]*"MSHW0153"',
                r"_DSM Method[^\n]*Args 4", r"_ADR Method[^\n]*Args 0",
                r"DGVI RegionField[^\n]*\[DGPX\]", r"\\_SB\.GGIV Method[^\n]*Args 1")):
            raise RuntimeError("Device namespace does not match reviewed firmware")
        scenarios = [
            ("present and powered by firmware", 0, 1, 1, 8), ("base absent", 1, 0, 0, 2),
            ("already powered", 2, 0, 0, 3), ("unsupported presence notification", 3, 0, 1, 4),
            ("failure acknowledgement", 4, 1, 1, 5), ("no power-good", 5, 1, 1, 6),
            ("no matching PCI identity", 6, 1, 1, 7), ("base removed during check", 7, 0, 1, 2),
            ("wrong root port", 8, 0, 0, 1), ("powered during check", 9, 0, 1, 3),
            ("empty capability report", 10, 0, 1, 4), ("invalid reply length", 11, 1, 1, 5),
            ("wrong platform device", 12, 0, 0, 1), ("not Darwin", 0, 0, 0, 1),
        ]
        for label,mode,calls,queries,result in scenarios:
            command = "osi install Darwin;" if label != "not Darwin" else ""
            log = run(BIN / "acpiexec", "-di", "-dr", "-b", command + f"execute RUNS {mode}",
                      work / "mock.aml", aml)
            vals = re.findall(r"^\s*\[Integer\] = ([0-9A-Fa-f]+)\s*$", log, re.M)
            if (len(vals) != 1 or int(vals[0], 16) != (calls << 16 | queries << 8 | result)
                    or "ACPI Error" in log):
                raise RuntimeError(f"{label}: unexpected simulation\n{log[-1200:]}")
        report = {"simulated_scenarios": len(scenarios), "dsdt_sha256": sha(dsdt),
                  "aml_sha256": sha(aml), "source_sha256": sha(ROOT / "gpu/acpi/SSDT-OGPU.dsl"),
                  "firmware_namespace_checked": True, "hardware_executed": False}
        (work / "report.json").write_text(json.dumps(report, indent=2) + "\n")
        work.rename(output)
    print(f"PASS: {len(scenarios)} simulated scenarios, two initializations each; real namespace checked.")
    print("Offline AML:", output / "SSDT-OGPU.aml")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captured_dsdt", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    build(args.captured_dsdt.resolve(), args.output.resolve())
