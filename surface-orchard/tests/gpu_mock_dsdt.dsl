// Synthetic firmware for acpiexec only. No OperationRegions or physical I/O.
DefinitionBlock ("", "DSDT", 2, "ORCHRD", "MOCKSB2", 1)
{
    Name (PRES, One)
    Name (PWRG, Zero)
    Name (BITS, 0x3F)
    Name (ACKN, Zero)
    Name (GOOD, One)
    Name (GPID, 0x1C2010DE)
    Name (DROP, Zero)
    Name (LATE, Zero)
    Name (BADQ, Zero)
    Name (BADA, Zero)
    Name (READ, Zero)
    Name (CALL, Zero)
    Name (QURY, Zero)
    Name (ADRV, 0x001C0004)
    Scope (\_SB)
    {
        Method (GGIV, 1, Serialized)
        {
            If (Arg0 == 0x02020004) {
                READ++
                If (DROP && (READ > One)) { Return (Zero) }
                If (LATE && (READ > One)) { PWRG = One }
                Return (PRES)
            }
            If (Arg0 == 0x02020003) { Return (PWRG) }
            Return (Ones)
        }
        Device (PCI0)
        {
            Name (_HID, EisaId ("PNP0A08"))
            Device (RP05) {
                Method (_ADR, 0) { Return (ADRV) }
                Name (ECFG, Buffer (4) {})
                CreateDWordField (ECFG, Zero, DGVI)
            }
        }
        Device (SHPS)
        {
            Name (_HID, "MSHW0153")
            Method (_DSM, 4, Serialized) {
                If ((Arg0 != ToUUID ("5515a847-ed55-4b27-8352-cd320e10360a")) || (Arg1 != One)) {
                    Return (Buffer () { 0xFF })
                }
                If (Arg2 == Zero) {
                    QURY++
                    If (BADQ) { Return (Buffer () {}) }
                    Local0 = Buffer (One) {}
                    Local0 [Zero] = BITS
                    Return (Local0)
                }
                If ((Arg2 != 5) || (ObjectType (Arg3) != One) || (Arg3 != One)) {
                    Return (Buffer () { 0xFF })
                }
                CALL++
                If (BADA) { Return (Buffer () { 0, 0 }) }
                PWRG = GOOD
                \_SB.PCI0.RP05.DGVI = GPID
                Local0 = Buffer (One) {}
                Local0 [Zero] = ACKN
                Return (Local0)
            }
        }
    }
    External (\_SB.OGPU._INI, MethodObj)
    External (\_SB.OGPU.RSLT, IntObj)
    Method (RUNS, 1, Serialized) {
        Switch (ToInteger (Arg0)) {
            Case (1) { PRES = Zero }
            Case (2) { PWRG = One }
            Case (3) { BITS = One }
            Case (4) { ACKN = 0xFF }
            Case (5) { GOOD = Zero }
            Case (6) { GPID = 0xFFFFFFFF }
            Case (7) { DROP = One }
            Case (8) { ADRV = 0x001C0005 }
            Case (9) { LATE = One }
            Case (10) { BADQ = One }
            Case (11) { BADA = One }
            Case (12) { \_SB.SHPS._HID = "ORCH9999" }
        }
        \_SB.OGPU._INI ()
        \_SB.OGPU._INI ()
        Return ((CALL << 16) | (QURY << 8) | \_SB.OGPU.RSLT)
    }
}
